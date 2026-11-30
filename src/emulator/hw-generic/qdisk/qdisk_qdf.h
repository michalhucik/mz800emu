/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file qdisk_qdf.h
 * @brief Převod obrazu Quick Disku ve formátu QDF na proud bajtů, který čte emulace (tvar MZQ).
 *
 * Formát QDF (zjištěno z bajtů obrazů, mutant mz1500-basic, DIAGNOZA kap. 1):
 *
 * | Část | Obsah |
 * |------|-------|
 * | hlavička 16 B | text `-QD format-` (11 B) a pět bajtů 0FFh |
 * | proud disku | bajty tak, jak je přečetla mechanika: mezery z nul a bloky |
 * | blok | několik bajtů 16h (v obrazech 9 až 10), značka 0A5h, obsah, CRC 2 B (nižší bajt napřed), za ním další bajty 16h |
 * | obsah prvního bloku | 1 B: počet dalších bloků |
 * | obsah dalších bloků | příznak 1 B (00h hlavička souboru, 05h tělo), délka dat 2 B (LE), data |
 *
 * CRC je CRC-16/ARC (polynom 8005h zrcadlově 0A001h, počátek 0, bez
 * závěrečné inverze) od značky 0A5h po poslední bajt obsahu.
 *
 * Emulace (qdisk_read_byte(), hledání synchronizace) přečte nejvýš 9 bajtů
 * a skončí na první dvojici bajtů rovné registrům WR6 a WR7; čas nemodeluje.
 * Proto se každý blok převádí na `00h 16h 16h 0A5h obsah CRC` - stejné
 * uvození jako ve formátu MZQ, který emulátor sám zapisuje. Mezery z nul,
 * synchronizační bajty navíc a hlavička 16 B se vypouštějí. Kontrolní součet
 * zůstává původní (2 B); MZQ místo něj nese text `CRC` (3 B), čtení emulace
 * jeho obsah nekontroluje.
 *
 * Modul je čisté C99: bez globálních proměnných, bez alokací (výstupní buffer
 * dává volající), bez závislosti na MZARCH a na zbytku emulátoru. Funkce jsou
 * reentrantní a smí se volat z libovolného vlákna.
 */

#ifndef QDISK_QDF_H
#define QDISK_QDF_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Velikost hlavičky souboru QDF v bajtech. */
#define QDISK_QDF_HEADER_SIZE 16

/** @brief Text na začátku hlavičky QDF (bez ukončovací nuly), délka QDISK_QDF_MAGIC_LEN. */
#define QDISK_QDF_MAGIC "-QD format-"

/** @brief Délka textu QDISK_QDF_MAGIC v bajtech. */
#define QDISK_QDF_MAGIC_LEN 11

/**
 * @brief Kolikrát smí být proud v souboru QDF delší než stopa emulace.
 *
 * Soubor QDF nese jednu stranu disku tak, jak ji přečetla mechanika: bajty
 * bloků i mezery mezi nimi. Celá strana je stejného řádu jako stopa
 * emulace (QDISK_FORMAT_SIZE v qdisk.h, 82 958 B); známé obrazy mají
 * 16 + 81 920 B (výjimečně o pár set bajtů víc). Násobek 4 dává rezervu pro
 * záznam s delšími mezerami (jiná rychlost čtení při pořízení obrazu,
 * `[neověřeno]` - takový obraz neznáme) a přitom drží načtení celého souboru
 * do paměti pod 0,5 MB. Delší soubor není jedna strana Quick Disku.
 */
#define QDISK_QDF_MAX_STREAM_FACTOR 4u

/**
 * @brief Výsledek rozboru obrazu QDF.
 *
 * Invarianty: bad_crc <= blocks; first_bad_block je platné jen při bad_crc > 0.
 */
typedef struct st_QDISK_QDF_INFO {
    unsigned blocks;            /**< Počet převedených bloků (včetně prvního s počtem bloků). */
    unsigned bad_crc;           /**< Počet převedených bloků, jejichž uložené CRC nesouhlasí se spočteným. */
    unsigned first_bad_block;   /**< Pořadí (od 0) prvního bloku s vadným CRC. */
    unsigned truncated;         /**< 1 = poslední nalezený blok přesahoval konec obrazu a vynechal se. */
} st_QDISK_QDF_INFO;

/**
 * @brief Zjistí, zda data začínají hlavičkou obrazu QDF.
 *
 * @param data Data souboru (smí být NULL, pak vrací 0).
 * @param size Velikost dat v bajtech.
 * @return 1 = data mají aspoň QDISK_QDF_HEADER_SIZE bajtů a začínají textem
 *         QDISK_QDF_MAGIC, jinak 0. Bajty 11 až 15 hlavičky se nekontrolují.
 */
int qdisk_qdf_is_qdf ( const uint8_t *data, size_t size );

/**
 * @brief Největší přípustná velikost souboru QDF.
 *
 * @param format_size Délka stopy emulace v bajtech (emulátor dává
 *                    QDISK_FORMAT_SIZE).
 * @return QDISK_QDF_HEADER_SIZE + QDISK_QDF_MAX_STREAM_FACTOR * format_size
 *         (zdůvodnění u QDISK_QDF_MAX_STREAM_FACTOR); při přetečení size_t
 *         SIZE_MAX.
 */
size_t qdisk_qdf_max_file_size ( size_t format_size );

/**
 * @brief Spočte CRC-16/ARC (polynom 0A001h, počátek 0, bez závěrečné inverze).
 *
 * @param data Data (smí být NULL jen při size 0).
 * @param size Délka dat v bajtech.
 * @return CRC; pro prázdná data 0. Kontrolní hodnota: bajty `A5 04` dají 937Ah.
 */
uint16_t qdisk_qdf_crc16 ( const uint8_t *data, size_t size );

/**
 * @brief Převede obraz QDF na proud bajtů ve tvaru MZQ.
 *
 * Bloky se hledají jen mimo data předchozího bloku: v mezeře se čeká na
 * bajt 16h, po kterém přímo následuje značka 0A5h. Délka bloku se bere
 * z obsahu (první blok 1 B, další 3 B + délka dat). Blok s vadným CRC se
 * převede také a započte do info->bad_crc. Blok, který přesahuje konec
 * obrazu, se vynechá a rozbor končí (info->truncated = 1).
 *
 * @param qdf Celý obsah souboru QDF včetně hlavičky.
 * @param qdf_size Velikost obsahu v bajtech.
 * @param out Výstupní buffer, nebo NULL: pak funkce jen spočte potřebnou
 *            velikost (návratová hodnota) a nic nezapisuje.
 * @param out_size Velikost bufferu out v bajtech (při out == NULL se ignoruje).
 * @param pad_to Výstup se za posledním blokem doplní nulami aspoň na tuto
 *               velikost (0 = nedoplňovat). Emulátor doplňuje na
 *               QDISK_FORMAT_SIZE jako u nového obrazu MZQ.
 * @param info Volitelný výsledek rozboru (smí být NULL); vyplní se vždy,
 *             i při chybě.
 * @return Počet bajtů výstupu (= potřebná velikost bufferu), nebo 0, když
 *         data nejsou QDF (qdisk_qdf_is_qdf() vrací 0) nebo out je menší než
 *         potřebná velikost (pak se do out nezapíše nic).
 * @post Při úspěchu out[0 .. návrat - 1] obsahuje převedený proud.
 */
size_t qdisk_qdf_to_stream ( const uint8_t *qdf, size_t qdf_size,
                             uint8_t *out, size_t out_size, size_t pad_to,
                             st_QDISK_QDF_INFO *info );

#ifdef __cplusplus
}
#endif

#endif /* QDISK_QDF_H */
