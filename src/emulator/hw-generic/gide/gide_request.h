/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file gide_request.h
 * @brief Zásahy GUI do karty GIDE přes emu vlákno (device_request.h).
 *
 * Funkce zásah jen zařadí, provede ho emu vlákno v device_request_poll(). Při záznamu
 * i přehrávání vstupů ho odmítne (DEVICE_REQ_REJECTED_REPLAY) beze změny karty.
 *
 * Obraz, který nejde použít, ohlásí zásah uživateli sám (baseui_show_message_tr());
 * výjimka je GIDE_IMG_ERR_EXISTS u @ref gide_request_create, na kterou se ptá menu.
 * Výsledek zásahu `rc` je en_GIDE_IMG_RESULT (0 = v pořádku), u základny 0.
 *
 * Všechny funkce: libovolné vlákno (typicky UI), na provedení nečekají a vrací pořadové
 * číslo zásahu z device_request_submit(); 0 = neplatný argument, nic se nezařadilo.
 */
#ifndef GIDE_REQUEST_H
#define GIDE_REQUEST_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Jméno zásahu @ref gide_request_create ve výsledku (st_DEVICE_REQ_RESULT::name). */
#define GIDE_REQUEST_CREATE_NAME "gide_create"

/**
 * @brief Zařadí připojení nebo odpojení karty (@ref gide_set_connected).
 *
 * Volba platí i pro INI, dřívější hodnota ze snapshotu ji nepřebije. Obrazy, které při
 * připojení nejdou otevřít, se ohlásí každý zvlášť; `rc` je důvod prvního z nich, karta
 * je i tak připojená.
 * @param on 1 = připojit, 0 = odpojit.
 * @return Pořadové číslo zásahu.
 */
uint32_t gide_request_set_connected(int on);

/**
 * @brief Zařadí změnu základny portů (@ref gide_set_base); volba platí i pro INI.
 * @param base Základna povolená podle @ref gide_base_is_allowed.
 * @return Pořadové číslo zásahu; 0 = nepovolená základna.
 */
uint32_t gide_request_set_base(unsigned base);

/**
 * @brief Zařadí vložení obrazu (@ref gide_drive_insert); při chybě zůstane dosavadní disk.
 * @param unit Disk 0 nebo 1.
 * @param path Cesta v UTF-8 (zkopíruje se).
 * @return Pořadové číslo zásahu; 0 = neplatný disk, prázdná nebo příliš dlouhá cesta.
 */
uint32_t gide_request_insert(int unit, const char *path);

/**
 * @brief Zařadí nové připojení disku podle INI (@ref gide_drive_reopen).
 * @param unit Disk 0 nebo 1.
 * @return Pořadové číslo zásahu; 0 = neplatný disk.
 */
uint32_t gide_request_reopen(int unit);

/**
 * @brief Zařadí vysunutí disku (@ref gide_drive_eject).
 * @param unit Disk 0 nebo 1.
 * @return Pořadové číslo zásahu; 0 = neplatný disk.
 */
uint32_t gide_request_eject(int unit);

/**
 * @brief Zařadí volbu Read-only (@ref gide_drive_set_readonly).
 *
 * Když obraz po změně volby nejde otevřít, volba platí a disk je zavřený.
 * @param unit Disk 0 nebo 1.
 * @param on   1 = jen pro čtení.
 * @return Pořadové číslo zásahu; 0 = neplatný disk.
 */
uint32_t gide_request_set_readonly(int unit, int on);

/**
 * @brief Zařadí založení prázdného obrazu (@ref gide_image_create) a jeho vložení do disku.
 *
 * Existující soubor bez @p overwrite zůstane beze změny a `rc` je GIDE_IMG_ERR_EXISTS bez
 * hlášení uživateli. Při jiné chybě založení i při chybě vložení zůstane dosavadní disk;
 * založený soubor se při chybě vložení nemaže.
 * @param unit      Disk 0 nebo 1.
 * @param path      Cesta v UTF-8 (zkopíruje se); relativní je vůči cfg_dir.
 * @param mib       Velikost v MiB: 8, 32 nebo 128.
 * @param overwrite 1 = existující soubor přepsat.
 * @return Pořadové číslo zásahu; 0 = neplatný disk, velikost nebo cesta.
 * @note Nuly se zapisují na emu vlákně pod zámkem stavu zařízení: po dobu zápisu stojí
 *       emulace i kreslení menu.
 */
uint32_t gide_request_create(int unit, const char *path, unsigned mib, int overwrite);

#ifdef __cplusplus
}
#endif

#endif /* GIDE_REQUEST_H */
