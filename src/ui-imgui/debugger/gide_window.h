/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file gide_window.h
 * @brief Debugger: okno stavu karty GIDE (GIDE State) a kopie stavu, kterou kreslí.
 *
 * Okno je jen pro čtení. Hodnoty sbírá gide_view_fill() do @ref st_GIDE_VIEW, kreslení
 * už se stavu karty nedotkne.
 */
#ifndef GIDE_WINDOW_H_INCLUDED
#define GIDE_WINDOW_H_INCLUDED

#include <stdbool.h>
#include <stdint.h>

#include <string>

#include "emulator/hw-generic/gide/gide.h"

/** @brief Stav obrazu disku v kartě (řádek State okna). */
typedef enum en_GIDE_VIEW_IMAGE {
    GIDE_VIEW_IMAGE_NONE,      /**< Disk není vložený. */
    GIDE_VIEW_IMAGE_CARD_OFF,  /**< Obraz je zvolený, karta je odpojená a obraz tedy není otevřený. */
    GIDE_VIEW_IMAGE_OPEN,      /**< Obraz uživatele je otevřený. */
    GIDE_VIEW_IMAGE_TEMP,      /**< Otevřený je dočasný obraz emulátoru (vložený obsahem přes MCP, kopie pro přehrávání). */
    GIDE_VIEW_IMAGE_DETACHED,  /**< Obraz se zavřel jen pro běh (načtení snapshotu, záznam vstupů). */
    GIDE_VIEW_IMAGE_FAILED     /**< Obraz nejde otevřít, důvod je v open_result. */
} en_GIDE_VIEW_IMAGE;

/** @brief Skutečná ochrana otevřeného obrazu proti zápisu a její důvod. */
typedef enum en_GIDE_VIEW_PROTECTION {
    GIDE_VIEW_PROT_UNKNOWN, /**< Obraz není otevřený. */
    GIDE_VIEW_PROT_NO,      /**< Zápis je povolený. */
    GIDE_VIEW_PROT_USER,    /**< Volba uživatele Read-only. */
    GIDE_VIEW_PROT_IN_USE,  /**< Do souboru už zapisuje jiné médium. */
    GIDE_VIEW_PROT_FILE,    /**< Do souboru hostitel zapisovat nedovolí. */
    GIDE_VIEW_PROT_TEMP,    /**< Dočasný obraz jen pro čtení, jak o to požádalo vložení. */
    GIDE_VIEW_PROT_REPLAY   /**< Jinak zapisovatelný obraz chrání přehrání záznamu vstupů do resetu od uživatele. */
} en_GIDE_VIEW_PROTECTION;

/**
 * @brief Jeden disk karty v kopii stavu.
 *
 * Invariant: `present` je true jen u připojené karty s diskem na sběrnici; jinak je `ata`
 * vynulovaný. `status` a `error` jsou hodnoty, které by program po výběru tohoto disku
 * přečetl z registrů (u odpojené karty 00h, okno místo nich ukáže pomlčku).
 */
typedef struct st_GIDE_VIEW_DRIVE {
    en_GIDE_VIEW_IMAGE image;           /**< Stav obrazu. */
    std::string path;                   /**< Cesta otevřeného, jinak zvoleného obrazu; prázdná = žádný. */
    en_GIDE_IMG_RESULT open_result;     /**< Důvod u GIDE_VIEW_IMAGE_FAILED. */
    en_GIDE_VIEW_PROTECTION protection; /**< Ochrana proti zápisu. */
    bool present;                       /**< Disk odpovídá na sběrnici. */
    uint8_t status;                     /**< Registr Status s vlivem SRST a chybějícího disku. */
    uint8_t error;                      /**< Registr Error; chybějící disk zastupuje druhý. */
    st_GIDE_ATA_UNIT ata;               /**< Registry, geometrie a přenos disku. */
} st_GIDE_VIEW_DRIVE;

/** @brief Kopie stavu karty GIDE pro jeden snímek okna. */
typedef struct st_GIDE_VIEW {
    bool connected;                       /**< Karta je připojená; jinak jsou údaje sběrnice a hodin nulové. */
    unsigned base;                        /**< Základna portů. */
    uint8_t sel;                          /**< Vybraný disk: 0 = master, 1 = slave. */
    uint8_t devctl;                       /**< Registr Device Control. */
    uint8_t phase;                        /**< Příští bajt datového portu: 0 = dolní, 1 = horní. */
    uint8_t latch_lo;                     /**< Dolní bajt slova pro zápis (IC3). */
    uint8_t latch_hi;                     /**< Horní bajt slova z posledního čtení (IC4); zápis dolního bajtu ho nastaví na FFh. */
    uint8_t rtc[16];                      /**< Registry hodin 0 až 0Fh, jak by je teď program přečetl. */
    st_GIDE_VIEW_DRIVE drive[GIDE_UNITS]; /**< Disky: 0 = master, 1 = slave. */
} st_GIDE_VIEW;

/**
 * @brief Zkopíruje stav karty pro okno; kartu, hodiny ani obrazy nemění.
 *
 * Cesty a stav obrazů se kopírují pod zámkem stavu zařízení (emu vlákno je v zásazích
 * uvolňuje), registry hodin se počítají až po odemčení z kopie. Skaláry karty mění program
 * bez zámku: za běhu může kopie smíchat dva blízké okamžiky, v pauze je přesná.
 * @param[out] v Cíl; nesmí být NULL, přepíše se celý.
 * @pre UI vlákno. Drží-li volající zámek stavu zařízení už sám, funkce ho znovu nebere.
 * @post Zámek je ve stejném stavu jako před voláním.
 */
void gide_view_fill(st_GIDE_VIEW *v);

extern "C" {
/**
 * @brief Okno GIDE State: sběrnice karty, pásy Status a Error, oba disky vedle sebe a hodiny.
 *
 * V buildu bez karty nebo bez debuggeru nic nedělá.
 * @param p_open Příznak otevření; křížek a Esc ho nastaví na false. Nesmí být NULL.
 * @pre UI vlákno, uvnitř snímku ImGui, bez drženého zámku stavu zařízení.
 */
void imgui_gide_state_window(bool *p_open);
}

#endif /* GIDE_WINDOW_H_INCLUDED */
