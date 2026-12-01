/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file mz1500_pcg_project.h
 * @brief Soubor projektu okna PCG Editor (MZ-1500): převod projektu na JSON a zpět.
 *
 * Projekt nese data, se kterými okno pracuje: tři roviny PCG, paletu (port 0F1h), port 0F0h,
 * volitelně obsah VRAM 0D000h až 0DFFFh (obrazovka), volitelně rozvržení archu a sprity.
 * Soubor je JSON v UTF-8 (odsazení 2 mezery):
 *
 *     {
 *       "format": "mz800emu-pcg-project",
 *       "version": 1,
 *       "machine": "MZ-1500",
 *       "pcg": { "blue": "<base64, 8192 B>", "red": "<base64, 8192 B>", "green": "<base64, 8192 B>" },
 *       "palette": [0, 1, 2, 3, 4, 5, 6, 7],
 *       "port_f0": 3,
 *       "screen": { "vram": "<base64, 4096 B>" },
 *       "sheet": { "width": 32, "sections": "000:1x1;100:2x2c" },
 *       "sprites": [ { "name": "hero", "width": 2, "height": 2, "cells": [76, 77, 108, -1] } ]
 *     }
 *
 * Povinné členy: `format` (přesně @ref PCG_PROJECT_FORMAT), `version` (celé číslo 1 až
 * @ref PCG_PROJECT_VERSION), `machine` (`MZ-1500`), `pcg` (tři roviny, každá po dekódování
 * base64 přesně 8192 B), `palette` (8 celých čísel 0 až 7), `port_f0` (0 až 255). Volitelné:
 * `screen.vram` (přesně 4096 B v pořadí VRAM: text od 000h, kód PCG od 400h, atribut od 800h,
 * PCGHI od 0C00h), `sheet` (šířka 2 až 128 a úseky ve formátu mz1500_pcg_view_layout_to_text()),
 * `sprites` (nejvýš @ref PCG_SPRITES_MAX; `width` 1 až 40, `height` 1 až 25, `cells` přesně
 * width * height celých čísel -1 až 1023 po řádcích, -1 = prázdná buňka; jméno podle
 * mz1500_pcg_sprite_name_valid()). Neznámé členy se ignorují (rozšíření v téže verzi).
 * Base64 se čte přísně (RFC 4648, oddíl 4): jen abeceda `A`-`Z`, `a`-`z`, `0`-`9`, `+`, `/`,
 * délka násobek 4, doplnění `=` jen na konci; mezery, konce řádků a jiné znaky jsou chyba.
 *
 * Modul jako jediný z modulů okna PCG Editor používá GLib a json-glib (base64, parser,
 * generátor). Nemá podmínky na `MZARCH` ani nečte globály jádra, takže se dá testovat jako
 * STANDALONE.
 *
 * @par Vlákna
 * Funkce nemají stav; jsou reentrantní a smí je volat kterékoli vlákno nad daty, která mu patří.
 */

#ifndef MZ1500_PCG_PROJECT_H
#define MZ1500_PCG_PROJECT_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#include "mz1500_pcg_view.h"
#include "mz1500_pcg_sprite.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Hodnota členu `format` souboru projektu. */
#define PCG_PROJECT_FORMAT "mz800emu-pcg-project"
/** @brief Verze formátu, kterou modul zapisuje a nejvyšší, kterou čte. */
#define PCG_PROJECT_VERSION 1
/** @brief Hodnota členu `machine`. */
#define PCG_PROJECT_MACHINE "MZ-1500"
/** @brief Největší velikost souboru projektu v bajtech, kterou okno čte (větší soubor odmítne bez čtení). */
#define PCG_PROJECT_FILE_MAX (4u * 1024u * 1024u)
/** @brief Velikost obsahu VRAM v projektu (0D000h až 0DFFFh). */
#define PCG_PROJECT_VRAM_SIZE 4096

/**
 * @brief Projekt okna PCG Editor v paměti.
 *
 * Invarianty (po úspěšném mz1500_pcg_project_from_json(), a tak je má plnit i volající
 * mz1500_pcg_project_to_json()): položky `palette` 0 až 7; při `has_sheet` je `sheet_width`
 * 2 až 128 a `sheet_sections` platný zápis úseků ukončený nulou; `nsprites` nejvýš
 * @ref PCG_SPRITES_MAX a sprity `sprites[0 .. nsprites - 1]` platné (st_PCG_SPRITE). Pole
 * `vram` platí jen při `has_screen`.
 *
 * Struktura je velká (asi 520 KB kvůli spritům): drží se jen na haldě nebo staticky, **ne na
 * zásobníku**.
 */
typedef struct st_PCG_PROJECT {
    uint8_t plane[3][MZ1500_PCG_PLANE_SIZE];         /**< roviny 1 až 3 (modrá, červená, zelená), kód * 8 + řádek */
    uint8_t palette[8];                              /**< položka 0 až 7 -> barva 0 až 7 (port 0F1h) */
    uint8_t port_f0;                                 /**< port 0F0h: bit 0 PCG zapnuto, bit 1 priorita (ostatní bity se jen přenášejí) */
    bool has_screen;                                 /**< projekt nese obsah VRAM */
    uint8_t vram[PCG_PROJECT_VRAM_SIZE];             /**< VRAM 0D000h až 0DFFFh: text, kód PCG, atribut, PCGHI po 400h */
    bool has_sheet;                                  /**< projekt nese rozvržení archu */
    unsigned sheet_width;                            /**< šířka archu ve znacích */
    char sheet_sections[PCG_VIEW_LAYOUT_TEXT_MAX];   /**< úseky rozvržení (mz1500_pcg_view_layout_to_text()) */
    unsigned nsprites;                               /**< počet spritů */
    st_PCG_SPRITE sprites[PCG_SPRITES_MAX];          /**< sprity v pořadí seznamu */
} st_PCG_PROJECT;

/** @brief Výsledek čtení projektu (mz1500_pcg_project_from_json()). */
typedef enum en_PCG_PROJECT_ERR {
    PCG_PROJECT_OK = 0,        /**< projekt načten */
    PCG_PROJECT_ERR_JSON,      /**< text není JSON, nebo kořen není objekt */
    PCG_PROJECT_ERR_FORMAT,    /**< chybí nebo nesedí `format`, `version` (chybí, není celé číslo, < 1) nebo `machine` */
    PCG_PROJECT_ERR_VERSION,   /**< `version` je vyšší než @ref PCG_PROJECT_VERSION (soubor z novější verze emulátoru) */
    PCG_PROJECT_ERR_PCG,       /**< `pcg` chybí, nebo některá rovina chybí, není přísně platné base64 či nemá po dekódování 8192 B */
    PCG_PROJECT_ERR_PALETTE,   /**< `palette` nemá 8 celých čísel 0 až 7, nebo `port_f0` chybí či je mimo 0 až 255 */
    PCG_PROJECT_ERR_SCREEN,    /**< `screen` není objekt, nebo `screen.vram` chybí, není přísně platné base64 či nemá po dekódování 4096 B */
    PCG_PROJECT_ERR_SPRITES    /**< `sprites` není pole, má víc než 256 položek, nebo je některý sprite neplatný */
} en_PCG_PROJECT_ERR;

/**
 * @brief Zapíše projekt jako JSON (formát v popisu souboru, odsazení 2 mezery).
 *
 * Členy `screen` a `sheet` se zapíšou jen při `has_screen` a `has_sheet`; `sprites` vždy
 * (i prázdné pole).
 *
 * @param p Projekt; nesmí být NULL. Má splňovat invarianty @ref st_PCG_PROJECT (modul hodnoty
 *          nekontroluje; buňky mimo `w x h` spritu se nezapisují).
 * @return Text JSON v UTF-8 ukončený nulou (uvolnit g_free()); NULL při chybě generátoru.
 */
char *mz1500_pcg_project_to_json(const st_PCG_PROJECT *p);

/**
 * @brief Přečte projekt z JSON.
 *
 * Text se parsuje do pracovní kopie na haldě a do @p out se zkopíruje až po úspěchu celého
 * čtení; při chybě se @p out nemění. Neplatný `sheet` (není objekt, šířka mimo 2 až 128,
 * úseky nejdou přečíst nebo blok je širší než arch) projekt neodmítne: vynechá se
 * (`has_sheet = false`) a nastaví se @p sheet_ignored. Neznámé členy se ignorují.
 *
 * @param text Text (nemusí být ukončený nulou); NULL nebo `len == 0` = @ref PCG_PROJECT_ERR_JSON.
 * @param len  Délka textu v bajtech.
 * @param[out] out Projekt; nesmí být NULL.
 * @param[out] sheet_ignored true = `sheet` byl neplatný a vynechal se; smí být NULL. Při chybě se nemění.
 * @return @ref PCG_PROJECT_OK, nebo první zjištěná chyba v pořadí výčtu kontrol (formát, verze,
 *         roviny, paleta, obrazovka, sprity).
 */
en_PCG_PROJECT_ERR mz1500_pcg_project_from_json(const char *text, size_t len, st_PCG_PROJECT *out, bool *sheet_ignored);

#ifdef __cplusplus
}
#endif

#endif /* MZ1500_PCG_PROJECT_H */
