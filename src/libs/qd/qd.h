/**
 * @file   qd.h
 * @author Michal Hucik <hucik@ordoz.com>
 * @version 0.4.2
 * @brief  Jádro knihovny pro obrazy Quick Disku (MZ-1F11, MZ-1E19, Sharp MZ-700/800/1500).
 *
 * Quick Disk zapisuje na disk jednu spirálovou stopu. Stopa je řada bloků
 * oddělených mezerami; Z80 SIO v synchronním režimu najde blok podle dvou
 * bajtů 16h (synchronizace). Blok tvoří:
 *
 * | Část | Obsah |
 * |------|-------|
 * | mezera | bajty 00h (na disku: vysílač vypnutý) |
 * | synchronizace | aspoň dva bajty 16h |
 * | značka | 1 B, standardně 0A5h (chráněné disky mají jinou, např. 01h) |
 * | tělo | první blok stopy: 1 B počtu bloků; vzor po formátování: 55h, 0AAh, ...; ostatní: příznak, délka LE, data |
 * | konec | QDF: 2 B CRC-16 od značky; MZQ: text `CRC` |
 *
 * Knihovna zná dva formáty obrazu:
 *
 * - **MZQ** - proud bloků bez skutečných mezer (jeden bajt 00h před
 *   synchronizací), konec bloku je text `CRC`. Velikost není pevná.
 * - **QDF** - formát Norixe (VirtuaQD, 2014): 16 B hlavička `-QD format-`
 *   a záznam celého průchodu hlavy po bajtech, 81 920 B, s mezerami
 *   a skutečným CRC.
 *
 * Jádro pracuje nad pamětí. Obraz (st_QD_IMAGE) drží celý soubor; rozbor
 * stopy (qd_layout_scan()) najde bloky tak, jak by je hledal Z80 SIO:
 * hledá dvojici 16h 16h kdekoli, takže přejde i zbytky starého záznamu
 * mezi bloky. Co knihovna nezná, nemění.
 *
 * Podklady: `emu-experiments/qd-lib/plans/E0-format.md` (výpis ROM MZ-800,
 * pokusy v emulátoru, rozbor 113 obrazů QDF), báze mz800-knowledge
 * `reference/agent/hw/15-quick-disk.md`.
 *
 * @par Changelog:
 * - 2026-12-14: první verze (0.1.0): jádro, obraz, rozbor a kontrola stopy, hlavička souboru, zapisovač bloků
 * - 2026-12-14: 0.2.0: QDF (qd_qdf.h) a převody; surový blok v QDF jen s 16h nebo koncem stopy za CRC,
 *   surový blok i v MZQ (konec podle textu `CRC`), synchronizace s nulami za ní není blok,
 *   qd_gap_before(), qd_layout_stray_bytes()
 * - 2026-12-14: 0.3.0: soubory na disku (qd_dir.h), chyby QD_ERROR_DAMAGED, PROTECTED, EXISTS, NOT_FOUND
 * - 2026-12-14: 0.4.0: qd_crc16_update() veřejná (CRC po bajtech pro emulaci stopy QDF)
 * - 2026-12-16: 0.4.1: opravy qd_layout_scan(): blok hned za řadou 16h (bez mezery nul) se nepřeskočí;
 *   bajty před synchronizací bez bloku se počítají do zbylých; počet se nečte za koncem useknuté stopy
 *   (has_count = 0)
 * - 2026-12-17: 0.4.2: qd_layout_scan(): surový blok MZQ nepohltí další blok za řadou 16h; QDF: blok 0A5h bez
 *   mezery stačí doložit platným CRC; čas rozboru QDF i MZQ roste s délkou stopy, ne s její druhou mocninou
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

#ifndef QD_H
#define QD_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stddef.h>

#include "../generic_driver/generic_driver.h"
#include "../mzf/mzf.h"


/** @brief Verze knihovny qd */
#define QD_VERSION "0.4.2"


/** @defgroup qd_constants Konstanty formátu
 *  @{ */

/** @brief Synchronizační bajt (WR6 a WR7 obvodu SIO, ROM MZ-800 `!SIOLD`) */
#define QD_SYNC                 0x16
/** @brief Standardní značka bloku (první bajt za synchronizací) */
#define QD_MARKER               0xA5
/** @brief Příznak bloku s hlavičkou souboru */
#define QD_FLAG_HEADER          0x00
/** @brief Příznak bloku s tělem souboru */
#define QD_FLAG_BODY            0x05
/** @brief Velikost hlavičky souboru na Quick Disku v bajtech */
#define QD_HEADER_SIZE          64
/** @brief Délka vzoru 55h / 0AAh, který zapíše formátování ROM MZ-800 (`QDFM`, 0EFFFh) */
#define QD_FORMAT_PATTERN_SIZE  0xEFFF
/** @brief První bajt vzoru po formátování */
#define QD_FORMAT_PATTERN_FIRST 0x55
/** @brief Nejvyšší počet bloků, který odpovídá skutečným souborům (127 souborů);
 *  hodnotu 0FFh mají některé chráněné disky */
#define QD_COUNT_MAX            0xFE

/** @brief Text, který v MZQ stojí místo CRC */
#define QD_MZQ_CRC_TEXT         "CRC"
/** @brief Délka konce bloku v MZQ (text `CRC`) */
#define QD_MZQ_TAIL_SIZE        3

/** @brief Hlavička obrazu QDF (11 znaků, za nimi 5 B rezervy 0FFh) */
#define QD_QDF_SIGNATURE        "-QD format-"
/** @brief Délka textu hlavičky QDF */
#define QD_QDF_SIGNATURE_SIZE   11
/** @brief Velikost hlavičky souboru QDF */
#define QD_QDF_HEADER_SIZE      16
/** @brief Délka stopy v QDF (80 x 1024 B) */
#define QD_QDF_TRACK_SIZE       81920
/** @brief Velikost souboru QDF */
#define QD_QDF_FILE_SIZE        ( QD_QDF_HEADER_SIZE + QD_QDF_TRACK_SIZE )
/** @brief Délka konce bloku v QDF (CRC-16, nižší bajt napřed) */
#define QD_QDF_TAIL_SIZE        2

/** @} */


/** @defgroup qd_gaps Kanonické mezery stopy QDF
 *  Hodnoty z obrazů QDF z atlasu (112 obrazů, E0 oddíl 5); odpovídají
 *  čekacím smyčkám ROM MZ-800 do 1 %.
 *  @{ */

/** @brief Nuly před prvním blokem stopy */
#define QD_GAP_FIRST            4826
/** @brief Nuly před druhým blokem (po bloku s počtem) */
#define QD_GAP_SECOND           2795
/** @brief Nuly před každým dalším blokem */
#define QD_GAP_OTHER            255
/** @brief Bajty 16h před značkou */
#define QD_SYNC_BEFORE          10
/** @brief Bajty 16h za CRC (vysílač po CRC posílá synchronizaci) */
#define QD_SYNC_AFTER           6

    /**
     * @brief Kanonická délka mezery (nuly) před blokem daného pořadí ve stopě QDF.
     * @param index Pořadí bloku od 0.
     * @return QD_GAP_FIRST pro 0, QD_GAP_SECOND pro 1, jinak QD_GAP_OTHER.
     */
    extern uint32_t qd_gap_before ( uint32_t index );

/** @} */


/** @brief Chybové kódy knihovny qd */
typedef enum en_QD_ERROR {
    QD_OK = 0,                  /**< operace úspěšná */
    QD_ERROR_ARG,               /**< neplatný argument (NULL, nesmyslná velikost) */
    QD_ERROR_ALLOC,             /**< selhala alokace paměti */
    QD_ERROR_IO,                /**< chyba čtení nebo zápisu přes generic_driver */
    QD_ERROR_FORMAT,            /**< data nejsou obraz očekávaného formátu */
    QD_ERROR_NO_COUNT,          /**< stopa nemá blok s počtem bloků */
    QD_ERROR_TRUNCATED,         /**< blok přesahuje konec stopy */
    QD_ERROR_NO_SPACE,          /**< data se do obrazu nevejdou */
    QD_ERROR_LIMIT,             /**< překročena mez počtu bloků nebo délky bloku */
    QD_ERROR_DAMAGED,           /**< rozsah počtu je porušený (lichý počet, chybí nebo je useknutý blok), úprava nejde (qd_dir.h) */
    QD_ERROR_PROTECTED,         /**< úprava by přepsala nebo přesunula chráněný blok za rozsahem počtu (qd_dir.h) */
    QD_ERROR_EXISTS,            /**< soubor s tím jménem na disku už je */
    QD_ERROR_NOT_FOUND,         /**< soubor na disku není */
} en_QD_ERROR;


/** @brief Formát obrazu */
typedef enum en_QD_FORMAT {
    QD_FORMAT_UNKNOWN = 0,      /**< neurčeno */
    QD_FORMAT_MZQ,              /**< MZQ: proud bloků, konec bloku text `CRC` */
    QD_FORMAT_QDF,              /**< QDF: 16 B hlavička a stopa 81 920 B */
} en_QD_FORMAT;


/** @brief Druh bloku podle těla */
typedef enum en_QD_BLOCK_KIND {
    QD_BLOCK_COUNT = 0,         /**< první blok stopy: 1 B počtu bloků */
    QD_BLOCK_HEADER,            /**< příznak 00h a délka 64: hlavička souboru */
    QD_BLOCK_BODY,              /**< příznak 05h: tělo souboru */
    QD_BLOCK_DATA,              /**< jiný příznak s délkou, konec sedí */
    QD_BLOCK_PATTERN,           /**< vzor po formátování 55h, 0AAh, ... bez příznaku a délky */
    QD_BLOCK_RAW,               /**< neznámé tělo bloku s jinou značkou než 0A5h; konec nalezen podle CRC (QDF) nebo textu `CRC` (MZQ), v MZQ i podle začátku dalšího bloku (QD_TAIL_TEXT_BAD) */
} en_QD_BLOCK_KIND;


/** @brief Stav konce bloku */
typedef enum en_QD_TAIL {
    QD_TAIL_CRC_OK = 0,         /**< QDF: CRC-16 sedí */
    QD_TAIL_CRC_BAD,            /**< QDF: CRC-16 nesedí */
    QD_TAIL_TEXT,               /**< MZQ: text `CRC` */
    QD_TAIL_TEXT_BAD,           /**< MZQ: na místě textu `CRC` je něco jiného */
    QD_TAIL_MISSING,            /**< konec bloku leží za koncem stopy */
} en_QD_TAIL;


/**
 * @brief Popis jednoho bloku nalezeného ve stopě.
 *
 * Všechny polohy jsou offsety od začátku stopy (u QDF za 16 B hlavičkou).
 *
 * Invarianty: `gap_start <= sync_offset < marker_offset < payload_offset
 * <= payload_offset + payload_size <= tail_offset <= end`; u bloku
 * s `tail == QD_TAIL_MISSING` je `end` délka stopy.
 */
typedef struct st_QD_BLOCK {
    en_QD_BLOCK_KIND kind;      /**< druh bloku */
    en_QD_TAIL tail;            /**< stav konce bloku */
    uint32_t gap_start;         /**< začátek úseku před blokem (konec předchozího bloku včetně 16h za ním) */
    uint32_t sync_offset;       /**< první bajt synchronizace 16h */
    uint32_t marker_offset;     /**< značka (první bajt za synchronizací, který není 16h) */
    uint32_t payload_offset;    /**< data bloku: za značkou (počet, vzor, surový blok), za příznakem a délkou (ostatní) */
    uint32_t payload_size;      /**< délka dat bloku */
    uint32_t tail_offset;       /**< konec bloku (CRC nebo text `CRC`) */
    uint32_t end;               /**< první bajt za koncem bloku */
    uint32_t post_sync;         /**< počet bajtů 16h hned za koncem bloku; když další blok začíná bez mezery, bez posledních dvou (jeho synchronizace) */
    uint8_t marker;             /**< značka (0A5h standardně) */
    uint8_t flag;               /**< příznak (QD_BLOCK_HEADER, BODY, DATA), jinak 0 */
    uint8_t gap_clean;          /**< 1 = úsek gap_start .. sync_offset obsahuje jen 00h */
    uint8_t reserved;           /**< zarovnání, 0 */
} st_QD_BLOCK;


/**
 * @brief Výsledek rozboru stopy.
 *
 * Vlastnictví: pole `blocks` alokuje qd_layout_scan(), uvolní qd_layout_free().
 *
 * Invarianty: `has_count` = 1 právě když `n_blocks > 0` (první blok je
 * vždy QD_BLOCK_COUNT) a bajt s počtem leží ve stopě; `count` je pak jeho
 * hodnota, jinak 0. Stopa useknutá hned za značkou prvního bloku má tedy
 * jeden blok, `truncated` = 1 a `has_count` = 0. Úsek před blokem začíná
 * tam, kde skončil předchozí blok a jeho bajty 16h: `gap_start` ==
 * předchozí `end + post_sync`, u prvního bloku 0.
 */
typedef struct st_QD_LAYOUT {
    en_QD_FORMAT format;        /**< formát, podle kterého se rozebíralo */
    uint32_t track_size;        /**< délka stopy */
    st_QD_BLOCK *blocks;        /**< nalezené bloky v pořadí na stopě */
    uint32_t n_blocks;          /**< počet nalezených bloků */
    uint32_t alloc_blocks;      /**< velikost pole blocks */
    uint8_t has_count;          /**< stopa má blok s počtem a jeho hodnota leží ve stopě */
    uint8_t count;              /**< hodnota bloku s počtem (2 x počet souborů) */
    uint8_t truncated;          /**< poslední blok přesahuje konec stopy */
    uint8_t reserved;           /**< zarovnání, 0 */
} st_QD_LAYOUT;


/**
 * @brief Obraz Quick Disku v paměti (celý soubor).
 *
 * Vlastnictví: `data` alokuje knihovna (malloc), uvolní qd_image_free().
 * Pro QDF je `size` vždy aspoň QD_QDF_HEADER_SIZE a stopa začíná na
 * offsetu QD_QDF_HEADER_SIZE.
 */
typedef struct st_QD_IMAGE {
    en_QD_FORMAT format;        /**< formát obrazu */
    uint8_t *data;              /**< bajty souboru */
    uint32_t size;              /**< délka souboru */
} st_QD_IMAGE;


/**
 * @brief Hlavička souboru na Quick Disku (64 B), hodnoty v pořadí hostitele.
 *
 * Rozložení na disku (little-endian):
 *
 * | Offset | Délka | Obsah | Offset v MZF |
 * |--------|-------|-------|--------------|
 * | 00h | 1 | typ | 00h |
 * | 01h | 17 | jméno a 0Dh | 01h |
 * | 12h | 2 | dva bajty navíc (QS je nevyplní, QX a BASIC zapíšou 0) | - |
 * | 14h | 2 | velikost | 12h |
 * | 16h | 2 | adresa uložení | 14h |
 * | 18h | 2 | adresa spuštění | 16h |
 * | 1Ah | 38 | komentář | 18h |
 *
 * Struktura není přímý obraz bajtů; převod dělají qd_file_header_decode()
 * a qd_file_header_encode().
 */
typedef struct st_QD_FILE_HEADER {
    uint8_t ftype;              /**< typ souboru (01h OBJ, 02h BTX, ...) */
    uint8_t fname[17];          /**< jméno v Sharp MZ ASCII včetně 0Dh a bajtů za ním, beze změny */
    uint8_t extra[2];           /**< bajty 12h a 13h beze změny */
    uint16_t fsize;             /**< velikost těla */
    uint16_t fstrt;             /**< adresa uložení */
    uint16_t fexec;             /**< adresa spuštění */
    uint8_t cmnt[38];           /**< komentář beze změny */
} st_QD_FILE_HEADER;

/** @brief Délka komentáře v hlavičce souboru QD */
#define QD_HEADER_CMNT_SIZE 38


/** @brief Volby převodu hlavičky MZF <-> QD */
typedef enum en_QD_CONV {
    QD_CONV_PLAIN = 0,          /**< jen přesun polí, typ beze změny */
    QD_CONV_ROM_TYPES = 1,      /**< MZF -> QD jako monitor QX: typ 04h -> 03h, 05h -> 02h */
} en_QD_CONV;


/** @defgroup qd_core Jádro
 *  @{ */

    /**
     * @brief Vrátí verzi knihovny (QD_VERSION).
     * @return Statický řetězec, nikdy NULL.
     */
    extern const char* qd_version ( void );

    /**
     * @brief Vrátí anglický popis chybového kódu.
     * @param err Chybový kód.
     * @return Statický řetězec, nikdy NULL; neznámý kód dá "Unknown error".
     */
    extern const char* qd_error_string ( en_QD_ERROR err );

    /**
     * @brief CRC-16 bloku Quick Disku (polynom 8005h zrcadlově, počátek 0, CRC-16/ARC).
     *
     * Na disku se počítá od značky včetně a ukládá nižším bajtem napřed.
     *
     * @param data Data (smí být NULL jen při len 0).
     * @param len Délka dat.
     * @return CRC.
     */
    extern uint16_t qd_crc16 ( const uint8_t *data, uint32_t len );

    /**
     * @brief Přidá jeden bajt do CRC-16/ARC (po bajtech, jako qd_crc16()).
     *
     * qd_crc16() nad daty d[0..n-1] = postupné volání s crc 0. Pro výpočet
     * v proudu bajtů (vysílač a přijímač SIO v emulaci stopy QDF).
     *
     * @param crc Dosavadní CRC (na začátku 0).
     * @param b Další bajt.
     * @return Nové CRC.
     */
    extern uint16_t qd_crc16_update ( uint16_t crc, uint8_t b );

    /**
     * @brief Určí formát obrazu podle obsahu.
     *
     * QDF má na začátku text QD_QDF_SIGNATURE. Ostatní data (i prázdná
     * nebo samé nuly) se berou jako MZQ, který hlavičku nemá; zda jsou
     * v něm bloky, řekne až qd_layout_scan().
     *
     * @param data Data souboru (smí být NULL jen při size 0).
     * @param size Délka.
     * @return QD_FORMAT_QDF nebo QD_FORMAT_MZQ.
     */
    extern en_QD_FORMAT qd_detect_format ( const uint8_t *data, uint32_t size );

/** @} */


/** @defgroup qd_image Obraz v paměti
 *  @{ */

    /**
     * @brief Vytvoří obraz z kopie dat.
     *
     * @param img Výstup; při chybě se vynuluje.
     * @param format Formát; QD_FORMAT_UNKNOWN = určit qd_detect_format().
     * @param data Data (smí být NULL jen při size 0).
     * @param size Délka.
     * @return QD_OK; QD_ERROR_ARG při NULL; QD_ERROR_FORMAT, když je zadaný
     *         QD_FORMAT_QDF a data nemají hlavičku QDF; QD_ERROR_ALLOC.
     * @post Při úspěchu img->data vlastní volající přes qd_image_free().
     */
    extern en_QD_ERROR qd_image_from_buffer ( st_QD_IMAGE *img, en_QD_FORMAT format, const uint8_t *data, uint32_t size );

    /**
     * @brief Načte celý obraz z handleru.
     *
     * @param img Výstup; při chybě se vynuluje.
     * @param h Otevřený handler (soubor nebo paměť).
     * @return QD_OK; QD_ERROR_ARG; QD_ERROR_IO (velikost nebo čtení selhalo);
     *         QD_ERROR_ALLOC.
     * @post Formát určí qd_detect_format(); data vlastní volající.
     */
    extern en_QD_ERROR qd_image_load ( st_QD_IMAGE *img, st_HANDLER *h );

    /**
     * @brief Zapíše celý obraz do handleru od offsetu 0 a zkrátí médium na jeho délku.
     *
     * @param img Obraz.
     * @param h Otevřený zapisovatelný handler.
     * @return QD_OK; QD_ERROR_ARG; QD_ERROR_IO.
     * @note Zkrácení (generic_driver_truncate()) se u handleru, který ho
     *       neumí, nebere jako chyba, když je médium stejně dlouhé jako obraz.
     */
    extern en_QD_ERROR qd_image_save ( const st_QD_IMAGE *img, st_HANDLER *h );

    /**
     * @brief Uvolní data obrazu a vynuluje strukturu. NULL je bez účinku.
     * @param img Obraz.
     */
    extern void qd_image_free ( st_QD_IMAGE *img );

    /**
     * @brief Vrátí stopu obrazu (u QDF bez 16 B hlavičky).
     *
     * @param img Obraz.
     * @param size Výstup: délka stopy (smí být NULL).
     * @return Ukazatel do img->data, nebo NULL, když obraz nemá data nebo
     *         je QDF kratší než hlavička.
     */
    extern uint8_t* qd_image_track ( const st_QD_IMAGE *img, uint32_t *size );

/** @} */


/** @defgroup qd_layout Rozbor stopy
 *  @{ */

    /**
     * @brief Najde ve stopě bloky tak, jak by je četl Z80 SIO.
     *
     * Postup od začátku stopy: hledá první dvojici 16h 16h (kdekoli, i za
     * zbytky starého záznamu), přeskočí další 16h, vezme značku a podle
     * druhu bloku tělo a konec (QDF: CRC-16 od značky, MZQ: 3 B, mají být
     * text `CRC`). Za blokem přeskočí bajty 16h a hledá dál. Když hned za
     * aspoň dvěma takovými 16h (bez mezery nul) začíná další blok, vezme
     * poslední dvě 16h jako jeho synchronizaci. Takový blok ale musí mít
     * platný konec (v QDF u jiné značky než 0A5h a za CRC 16h nebo konec
     * stopy), nebo značku 0A5h a tvar hlavičky či těla s délkou podle
     * předchozí hlavičky; značka 00h, v MZQ surový blok a v QDF zbytek
     * starého bloku s počtem bez 16h za koncem se tu neuznají. Co podmínku nesplní, zůstane
     * v úseku před dalším blokem jako zbylé bajty. První blok
     * stopy je vždy blok s počtem. Blok se vzorem pozná podle 55h 0AAh za
     * značkou. Blok s příznakem a délkou, jehož konec nesedí a jehož
     * značka není 0A5h, se hledá znovu jako surový blok (do 64 KB): v QDF
     * první místo, kde sedí CRC od značky a za CRC je 16h nebo konec stopy;
     * v MZQ první text `CRC`, za kterým je 00h, konec stopy, řada 16h a za
     * ní 00h nebo konec stopy, nebo aspoň dvě 16h a další blok; nehledá se
     * za synchronizací bloku, který by uznala pravidla výše, a když délka
     * v bloku sahá za ni, blok skončí před ní s vadným koncem. Když se
     * konec nenajde, zůstane jako blok s vadným koncem. Synchronizace, za
     * kterou je 6 nul (nebo nuly do konce stopy) a za nimi ne 16h, blok
     * nezačíná: jde o zbytek přerušeného zápisu (hypotéza), nuly by v QDF měly platné
     * CRC 0. Hledá se dál za ní a její bajty 16h i vše před ní patří do
     * úseku před dalším blokem (st_QD_BLOCK::gap_clean,
     * qd_layout_stray_bytes()).
     *
     * Čas roste s délkou stopy i u poškozených a uměle vyrobených obrazů.
     * V QDF si po dobu rozboru alokuje asi 6 x size bajtů a 256 KB.
     *
     * @param track Stopa (qd_image_track()).
     * @param size Délka stopy.
     * @param format QD_FORMAT_MZQ nebo QD_FORMAT_QDF (určuje konec bloku).
     * @param layout Výstup; při chybě je prázdný (bez alokace).
     * @return QD_OK i pro stopu bez bloků (n_blocks 0); QD_ERROR_ARG;
     *         QD_ERROR_ALLOC.
     * @post Při QD_OK volající uvolní layout přes qd_layout_free().
     */
    extern en_QD_ERROR qd_layout_scan ( const uint8_t *track, uint32_t size, en_QD_FORMAT format, st_QD_LAYOUT *layout );

    /**
     * @brief Rozebere stopu obrazu (zkratka pro qd_image_track() a qd_layout_scan()).
     * @param img Obraz.
     * @param layout Výstup.
     * @return Jako qd_layout_scan(); QD_ERROR_FORMAT, když obraz nemá stopu.
     */
    extern en_QD_ERROR qd_image_scan ( const st_QD_IMAGE *img, st_QD_LAYOUT *layout );

    /**
     * @brief Uvolní pole bloků a vynuluje rozbor. NULL je bez účinku.
     * @param layout Rozbor.
     */
    extern void qd_layout_free ( st_QD_LAYOUT *layout );

    /**
     * @brief Vrátí anglický název druhu bloku ("count", "header", "body", "data", "pattern", "raw").
     * @param kind Druh.
     * @return Statický řetězec, nikdy NULL.
     */
    extern const char* qd_block_kind_name ( en_QD_BLOCK_KIND kind );

    /**
     * @brief Spočítá nenulové bajty stopy mimo bloky.
     *
     * Počítají se úseky před každým blokem (`gap_start` až `sync_offset`)
     * a zbytek stopy za posledním blokem a jeho bajty 16h. Jsou to zbytky
     * starého záznamu (třeba konec vzoru po formátování za posledním
     * souborem); SIO je jako blok nepřečte, dokud v nich nenajde 16h 16h.
     *
     * @param track Stopa, ze které rozbor vznikl.
     * @param layout Rozbor (qd_layout_scan()).
     * @return Počet bajtů; 0 i při NULL.
     */
    extern uint32_t qd_layout_stray_bytes ( const uint8_t *track, const st_QD_LAYOUT *layout );

/**
 * @brief Souhrn kontroly rozboru stopy (qd_layout_check()).
 *
 * Bloky 1 až `count` za blokem s počtem patří souborům (dvojice hlavička
 * a tělo); bloky za nimi se počítají jako `extra_blocks` a knihovna je
 * zachovává beze změny. ROM bloky za rozsahem počtu nečte, proto se jejich
 * vadný konec počítá zvlášť (`extra_bad_tails`) a za problém se nebere.
 */
typedef struct st_QD_CHECK {
    uint8_t has_count;          /**< stopa začíná blokem s počtem */
    uint8_t count;              /**< hodnota počtu (0, když blok s počtem chybí) */
    uint8_t count_odd;          /**< počet je lichý (soubor bez těla) */
    uint8_t truncated;          /**< poslední blok přesahuje konec stopy */
    uint32_t n_blocks;          /**< nalezené bloky včetně bloku s počtem */
    uint32_t n_files;           /**< dvojice hlavička + tělo v rozsahu počtu */
    uint32_t missing_blocks;    /**< kolik bloků do počtu ve stopě chybí */
    uint32_t bad_pairs;         /**< bloky v rozsahu počtu, které netvoří dvojici hlavička + tělo */
    uint32_t extra_blocks;      /**< bloky za rozsahem počtu (ochrany, zbytky) */
    uint32_t bad_tails;         /**< bloky v rozsahu počtu (včetně bloku s počtem) s vadným koncem (CRC nesedí, chybí text `CRC`, konec za stopou) */
    uint32_t extra_bad_tails;   /**< bloky za rozsahem počtu s vadným koncem (zbytek stopy, který SIO vezme za blok) */
    uint32_t dirty_gaps;        /**< úseky před blokem, které nejsou jen 00h (zbytky starého záznamu) */
    uint32_t nonstd_markers;    /**< bloky se značkou jinou než 0A5h */
} st_QD_CHECK;

    /**
     * @brief Zkontroluje rozbor stopy: počet, dvojice souborů, konce bloků, mezery.
     *
     * Za problém se počítá: chybějící blok s počtem, lichý počet, méně
     * bloků než počet, blok v rozsahu počtu mimo pořadí hlavička + tělo,
     * vadný konec bloku v rozsahu počtu, oříznutý poslední blok. Bloky za
     * rozsahem počtu (i s vadným koncem), nečisté mezery a jiné značky se
     * jen sčítají (chráněné disky, zbytky starého záznamu).
     *
     * @param layout Rozbor (qd_layout_scan()).
     * @param check Výstup.
     * @return 1 = stopa bez problému, 0 = aspoň jeden problém, -1 = NULL argument.
     */
    extern int qd_layout_check ( const st_QD_LAYOUT *layout, st_QD_CHECK *check );

/** @} */


/** @defgroup qd_header Hlavička souboru
 *  @{ */

    /**
     * @brief Převede 64 B z disku na st_QD_FILE_HEADER.
     * @param src 64 B hlavičky (payload bloku QD_BLOCK_HEADER).
     * @param hdr Výstup.
     */
    extern void qd_file_header_decode ( const uint8_t *src, st_QD_FILE_HEADER *hdr );

    /**
     * @brief Převede st_QD_FILE_HEADER na 64 B pro disk.
     * @param hdr Hlavička.
     * @param dst Výstup, 64 B.
     */
    extern void qd_file_header_encode ( const st_QD_FILE_HEADER *hdr, uint8_t *dst );

    /**
     * @brief Hlavička QD z hlavičky MZF.
     *
     * Jméno (17 B) a typ beze změny, bajty 12h a 13h nulové (jako monitor QX),
     * velikost a adresy, komentář = prvních 38 B komentáře MZF.
     *
     * @param mzf Hlavička MZF s poli fsize, fstrt, fexec v pořadí hostitele
     *            (tak, jak ji vrací knihovna mzf).
     * @param conv QD_CONV_ROM_TYPES = typ 04h -> 03h a 05h -> 02h (monitor QX, 0F1CBh).
     * @param hdr Výstup.
     */
    extern void qd_file_header_from_mzf ( const st_MZF_HEADER *mzf, en_QD_CONV conv, st_QD_FILE_HEADER *hdr );

    /**
     * @brief Hlavička MZF z hlavičky QD.
     *
     * Typ a jméno beze změny, velikost a adresy, komentář: 38 B z QD, zbytek
     * nuly. Bajty 12h a 13h se ztratí (MZF je nemá). Typ se nemění (ROM
     * opačný převod nedělá).
     *
     * @param hdr Hlavička QD.
     * @param mzf Výstup v pořadí hostitele (jako knihovna mzf).
     */
    extern void qd_file_header_to_mzf ( const st_QD_FILE_HEADER *hdr, st_MZF_HEADER *mzf );

/** @} */


/** @defgroup qd_writer Zapisovač bloků
 *  Skládá novou stopu blok po bloku v kanonickém tvaru formátu:
 *  MZQ = 00h, 16h 16h, značka, tělo, text `CRC`; QDF = kanonické mezery
 *  (QD_GAP_*), QD_SYNC_BEFORE x 16h, značka, tělo, CRC-16, QD_SYNC_AFTER x 16h.
 *  @{ */

/**
 * @brief Rozpracovaná stopa.
 *
 * Vlastnictví: `data` alokuje zapisovač, převezme ho qd_writer_finish()
 * do obrazu, jinak uvolní qd_writer_free().
 */
typedef struct st_QD_WRITER {
    en_QD_FORMAT format;        /**< formát stopy */
    uint8_t *data;              /**< bajty stopy (u QDF i s hlavičkou) */
    uint32_t size;              /**< zapsáno bajtů */
    uint32_t alloc;             /**< alokováno bajtů */
    uint32_t limit;             /**< nejvyšší povolená délka souboru (0 = bez meze) */
    uint32_t n_blocks;          /**< zapsáno bloků */
    en_QD_ERROR error;          /**< první chyba; po ní další zápisy nic nedělají */
} st_QD_WRITER;

    /**
     * @brief Začne novou stopu.
     * @param w Zapisovač.
     * @param format QD_FORMAT_MZQ nebo QD_FORMAT_QDF.
     * @param limit Nejvyšší délka souboru; 0 = u QDF QD_QDF_FILE_SIZE, u MZQ bez meze.
     * @return QD_OK; QD_ERROR_ARG; QD_ERROR_ALLOC.
     * @post U QDF je zapsaná hlavička (text a 5 x 0FFh).
     */
    extern en_QD_ERROR qd_writer_begin ( st_QD_WRITER *w, en_QD_FORMAT format, uint32_t limit );

    /**
     * @brief Zapíše blok s počtem bloků (má být první).
     * @param w Zapisovač.
     * @param marker Značka (QD_MARKER).
     * @param count Počet bloků.
     * @return QD_OK nebo první chyba zapisovače (QD_ERROR_NO_SPACE při překročení meze).
     */
    extern en_QD_ERROR qd_writer_count ( st_QD_WRITER *w, uint8_t marker, uint8_t count );

    /**
     * @brief Zapíše blok s příznakem, délkou a daty.
     * @param w Zapisovač.
     * @param marker Značka (QD_MARKER).
     * @param flag Příznak (QD_FLAG_HEADER, QD_FLAG_BODY, ...).
     * @param data Data (smí být NULL jen při len 0).
     * @param len Délka dat (nejvýš 0FFFFh).
     * @return QD_OK nebo první chyba zapisovače.
     */
    extern en_QD_ERROR qd_writer_block ( st_QD_WRITER *w, uint8_t marker, uint8_t flag, const uint8_t *data, uint32_t len );

    /**
     * @brief Zapíše blok se vzorem po formátování (55h, 0AAh, ...).
     * @param w Zapisovač.
     * @param marker Značka (QD_MARKER).
     * @param len Délka vzoru (QD_FORMAT_PATTERN_SIZE).
     * @return QD_OK nebo první chyba zapisovače.
     */
    extern en_QD_ERROR qd_writer_pattern ( st_QD_WRITER *w, uint8_t marker, uint32_t len );

    /**
     * @brief Zapíše blok s libovolným tělem beze změny (surový blok z jiného obrazu).
     * @param w Zapisovač.
     * @param marker Značka.
     * @param body Tělo bloku (vše mezi značkou a koncem).
     * @param len Délka těla.
     * @return QD_OK nebo první chyba zapisovače.
     */
    extern en_QD_ERROR qd_writer_raw ( st_QD_WRITER *w, uint8_t marker, const uint8_t *body, uint32_t len );

    /**
     * @brief Dokončí stopu a předá ji do obrazu.
     *
     * QDF se doplní nulami na QD_QDF_FILE_SIZE; MZQ se doplní nulami na
     * `pad_to`, je-li větší než zapsaná délka.
     *
     * @param w Zapisovač; po volání je prázdný.
     * @param pad_to Cílová délka MZQ (0 = bez doplnění); u QDF se nebere v úvahu.
     * @param img Výstup.
     * @return QD_OK; první chyba zapisovače (pak se nic nepředá a zapisovač
     *         se uvolní); QD_ERROR_NO_SPACE, když je QDF delší než stopa;
     *         QD_ERROR_ALLOC.
     */
    extern en_QD_ERROR qd_writer_finish ( st_QD_WRITER *w, uint32_t pad_to, st_QD_IMAGE *img );

    /**
     * @brief Uvolní rozpracovanou stopu. NULL je bez účinku.
     * @param w Zapisovač.
     */
    extern void qd_writer_free ( st_QD_WRITER *w );

/** @} */

#ifdef __cplusplus
}
#endif

#endif /* QD_H */
