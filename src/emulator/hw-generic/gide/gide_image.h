/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file gide_image.h
 * @brief Soubor obrazu disku karty GIDE: otevření, sektory, založení prázdného obrazu.
 *
 * Obraz je holá posloupnost sektorů po 512 B bez hlavičky. Délka je násobek 512 B,
 * nejméně @ref GIDE_MIN_SECTORS a nejvýš @ref GIDE_MAX_SECTORS sektorů. Obraz se při
 * provozu nikdy nezvětší.
 *
 * Zápis sektoru se hlásí jako úspěšný, až data převzal operační systém hostitele
 * (soubor nemá buffer v procesu). Fyzická synchronizace s úložištěm se nedělá.
 *
 * Cesty jsou v UTF-8; relativní cesty rozřeší volající (viz gide.h).
 */
#ifndef GIDE_IMAGE_H
#define GIDE_IMAGE_H

#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>

#include "../fdc/fdc_fileid.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Výsledek práce s obrazem; text pro uživatele vrací @ref gide_image_result_text. */
typedef enum en_GIDE_IMG_RESULT {
    GIDE_IMG_OK = 0,      /**< V pořádku. */
    GIDE_IMG_ERR_OPEN,    /**< Soubor nejde otevřít nebo založit. */
    GIDE_IMG_ERR_SIZE,    /**< Nepodporovaná velikost obrazu. */
    GIDE_IMG_ERR_EXISTS,  /**< Soubor už existuje a přepis nebyl povolen. */
    GIDE_IMG_ERR_IN_USE,  /**< Soubor drží emulátor (vložené médium, výstup, SD karta Unicardu, dočasný obraz karty), nebo patří uživateli karty. */
    GIDE_IMG_ERR_WRITE    /**< Zápis do souboru selhal. */
} en_GIDE_IMG_RESULT;

/**
 * @brief Otevřený obraz disku.
 *
 * Invariant: zavřený obraz je celý vynulovaný (`fp == NULL`, `sectors == 0`), otevřený
 * má platné `fp`, `path` i `sectors`. Vlastnictví: struktura vlastní `fp`, `path` i `id`,
 * uvolní je @ref gide_image_close. Nesmí se kopírovat (identita souboru); přesun do jiné
 * struktury je možný jen s vynulováním zdroje.
 */
typedef struct st_GIDE_IMAGE {
    FILE *fp;           /**< Soubor bez bufferu; "r+b", u obrazu jen pro čtení "rb". */
    char *path;         /**< Cesta, kterou dostalo otevření (UTF-8). */
    uint32_t sectors;   /**< Počet sektorů. */
    bool readonly;      /**< Skutečná ochrana: na přání volajícího, nebo soubor nejde otevřít k zápisu. */
    bool in_use;        /**< Chráněný proto, že do souboru zapisuje jiné médium; plní gide.c. */
    st_FDC_FILEID id;   /**< Identita souboru pro hledání druhého držitele. */
} st_GIDE_IMAGE;

/**
 * @brief Ověří délku obrazu.
 * @param bytes Délka souboru v bajtech.
 * @return GIDE_IMG_OK, nebo GIDE_IMG_ERR_SIZE (není násobek 512 B, pod nebo nad mezemi).
 */
en_GIDE_IMG_RESULT gide_image_check_size(uint64_t bytes);

/**
 * @brief Otevře existující obraz.
 *
 * Soubor, který nejde otevřít k zápisu, se otevře jen pro čtení a nastaví `readonly`.
 * Jiné držitele téhož souboru nehledá (dělá to gide.c a předá @p want_readonly).
 * @param img           Zavřený (vynulovaný) obraz.
 * @param path          Cesta (UTF-8, zkopíruje se).
 * @param want_readonly true = otevřít jen pro čtení.
 * @return GIDE_IMG_OK, GIDE_IMG_ERR_OPEN nebo GIDE_IMG_ERR_SIZE.
 * @post Při chybě zůstane @p img zavřený; chybějící soubor se nezakládá.
 */
en_GIDE_IMG_RESULT gide_image_open(st_GIDE_IMAGE *img, const char *path, bool want_readonly);

/**
 * @brief Zavře obraz a vynuluje strukturu. Zavřený obraz nechá být.
 * @param img Obraz.
 */
void gide_image_close(st_GIDE_IMAGE *img);

/**
 * @brief Přečte sektor.
 * @param img Otevřený obraz.
 * @param lba Číslo sektoru.
 * @param buf Cíl, 512 B.
 * @return 0 = přečteno, -1 = sektor mimo obraz nebo chyba hostitele (obsah @p buf pak není určen).
 */
int gide_image_read(st_GIDE_IMAGE *img, uint32_t lba, uint8_t *buf);

/**
 * @brief Přečte souvislý úsek sektorů.
 * @param img   Otevřený obraz.
 * @param lba   První sektor.
 * @param count Počet sektorů.
 * @param buf   Cíl, `count` * 512 B.
 * @return 0 = přečteno, -1 = jako @ref gide_image_read.
 */
int gide_image_read_sectors(st_GIDE_IMAGE *img, uint32_t lba, uint32_t count, uint8_t *buf);

/**
 * @brief Zapíše sektor.
 * @param img Otevřený obraz.
 * @param lba Číslo sektoru.
 * @param buf Data, 512 B.
 * @return 0 = data převzal operační systém; -1 = obraz je jen pro čtení, sektor je mimo
 *         obraz, nebo chyba hostitele (sektor pak může být zapsaný zčásti).
 * @post Délka souboru se nemění.
 */
int gide_image_write(st_GIDE_IMAGE *img, uint32_t lba, const uint8_t *buf);

/**
 * @brief Má soubor otevřený některý disk IDE8?
 *
 * IDE8 si identitu souboru nepamatuje a mediafile_writer_find() ho nezná, porovnává se
 * proto cesta jeho otevřeného obrazu. IDE8 otvírá obraz vždy k zápisu.
 * @param id Identita souboru.
 * @return true = ano.
 */
bool gide_image_open_in_ide8(const st_FDC_FILEID *id);

/**
 * @brief Založí prázdný obraz vyplněný nulami.
 *
 * Soubor, který drží emulátor (media_exit_file_in_use(), připojený ROM Disk), odmítne
 * vždy, i s @p overwrite; důvod vypíše na stderr. U RAM disků se pozná jen záloha, do
 * které se právě zapisuje.
 *
 * Obraz se zapíše do nového dočasného souboru vedle cíle (`<cíl>.XXXXXX`), zavře a teprve
 * hotový cíl nahradí přejmenováním. Při přepisu je proto na disku hostitele na chvíli
 * starý i nový obraz a adresář musí dovolit založit soubor. Cílem symbolického odkazu je
 * soubor, na který ukazuje, odkaz zůstane. Mimo Windows přepsaný soubor zachová práva.
 * Když proces skončí násilím uprostřed, dočasný soubor zůstane a nic ho nesmaže.
 * @param path      Cesta (UTF-8).
 * @param mib       Velikost v MiB: 8, 32 nebo 128.
 * @param overwrite true = existující soubor přepsat.
 * @return GIDE_IMG_OK, jinak důvod: GIDE_IMG_ERR_EXISTS i tehdy, když se soubor bez
 *         @p overwrite objevil až během zápisu; GIDE_IMG_ERR_OPEN = cíl není soubor nebo je
 *         jen pro čtení, nebo nejde založit dočasný soubor; GIDE_IMG_ERR_WRITE = selhal zápis
 *         nebo nahrazení.
 * @post Při chybě je cíl beze změny (i když neexistoval) a dočasný soubor smazaný.
 * @pre Emu vlákno (čte stav médií).
 */
en_GIDE_IMG_RESULT gide_image_create(const char *path, unsigned mib, bool overwrite);

#ifdef MZTEST_HEADLESS
/** @brief [test] Místo v gide_image_create(), na kterém se volá háček testu. */
typedef enum en_GIDE_IMG_TEST_STAGE {
    GIDE_IMG_TEST_WRITE = 0, /**< Po zápisu první části dočasného souboru. */
    GIDE_IMG_TEST_TARGET,    /**< Dočasný soubor je hotový a zavřený, cíl se ještě nezměnil. */
    GIDE_IMG_TEST_REPLACE    /**< Těsně před přejmenováním dočasného souboru na cíl. */
} en_GIDE_IMG_TEST_STAGE;

/**
 * @brief [test] Háček volaný během gide_image_create().
 * @param stage Místo.
 * @param tmp   Cesta dočasného souboru.
 * @param path  Cesta cíle.
 * @return true = pokračovat, false = krok selhal.
 */
typedef bool (*gide_image_test_hook_fn)(en_GIDE_IMG_TEST_STAGE stage, const char *tmp, const char *path);

/**
 * @brief [test] Nastaví háček gide_image_create(), platí do dalšího volání.
 * @param fn Háček, NULL = žádný.
 */
void gide_image_test_create_hook(gide_image_test_hook_fn fn);
#endif

/**
 * @brief Anglický popis výsledku pro uživatele.
 *
 * Texty jsou označené N_(); UI je přeloží gettextem, jádro přes baseui_translate().
 * @param r Výsledek.
 * @return Statický řetězec, nikdy NULL.
 */
const char *gide_image_result_text(en_GIDE_IMG_RESULT r);

#ifdef __cplusplus
}
#endif

#endif /* GIDE_IMAGE_H */
