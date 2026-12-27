/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file vram_viewer_files.h
 * @brief Soubory okna VRAM Viewer: obraz pohledu do PNG, uložení a načtení surových rovin (vnitřní rozhraní těla).
 *
 * Ukládaná data se složí v okamžiku volby v nabídce, takže soubor nese to, co okno ukazovalo, i když
 * emulace pod souborovým dialogem běží dál. Načtený soubor jde do stroje až po potvrzení dotazu.
 *
 * @par Vlákna
 * Jen UI vlákno.
 */

#ifndef VRAM_VIEWER_FILES_H
#define VRAM_VIEWER_FILES_H

#include <stddef.h>
#include <stdint.h>

#include "emulator/debugger/vram_view/vram_view.h"
#include "ui-imgui/debugger/vram_viewer/vram_viewer_window.h"

/** @brief Cíl uložení nebo načtení "všechny roviny" (jinak index roviny 0..3). */
#define VV_PLANES_ALL 4

/**
 * @brief Tlačítka Load a Save v liště s nabídkami.
 * @param snap Snímek; při `valid == false` jsou zakázaná.
 * @pre Uvnitř nástrojové lišty okna.
 */
void vv_files_buttons(const st_VRAM_VIEW_SNAP *snap);

/**
 * @brief Vyřídí volbu z nabídky a kreslí souborové dialogy, dotaz před načtením a chyby (každý snímek).
 * @param snap Snímek. @param o Opravené volby pohledu.
 * @param l    Rozvržení obrazu tohoto snímku. @param img Obraz z vram_view_render() pro @p l.
 * @pre Uvnitř okna, mimo vnořená okna.
 */
void vv_files_dialogs(const st_VRAM_VIEW_SNAP *snap, const st_VRAM_VIEW_OPTS *o, const st_VRAM_VIEW_LAYOUT *l, const uint8_t *img);

/** @brief Zahodí rozpracovanou operaci (zavření okna). */
void vv_files_reset(void);

/**
 * @brief Obraz pohledu pro PNG: RGBA po bajtech, `l->w` x `l->h * l->y_aspect` bodů.
 *
 * Bod obrazu je jeden bod výsledku, na výšku `l->y_aspect` bodů. Barvy pohledu jsou vždy ve schématu
 * Normal bez ohledu na schéma displeje; body bez dat jsou průhledné.
 *
 * @return Data (uvolnit g_free()), NULL bez platného snímku.
 */
uint8_t *vv_files_rgba(const st_VRAM_VIEW_SNAP *snap, const st_VRAM_VIEW_OPTS *o, const st_VRAM_VIEW_LAYOUT *l, const uint8_t *img);

/**
 * @brief Zapíše zprávu výsledku zápisu do stroje do stavového řádku okna (vram_viewer_view.cpp).
 * @param res Výsledek zápisu. @param ok_text Přeložený text úspěchu.
 */
void vv_write_message(en_VRAM_VIEWER_WRITE res, const char *ok_text);

/** @brief Zapíše úspěch do stavového řádku okna (vram_viewer_view.cpp). */
void vv_ok_message(const char *text);

#ifdef MZTEST_HEADLESS
/** @brief [test] Data čekající na souborový dialog Save; NULL = žádná. */
const uint8_t *vv_files_test_pending(size_t *len);
/** @brief [test] Souborový dialog Save potvrzený s cestou @p path. */
void vv_files_test_save(const char *path);
/** @brief [test] Souborový dialog Load potvrzený s cestou @p path pro cíl @p target. */
void vv_files_test_load(const char *path, int target);
/** @brief [test] Otevřený modál: 0 žádný, 1 dotaz před načtením, 2 chyba. */
int vv_files_test_modal(void);
#endif

#endif /* VRAM_VIEWER_FILES_H */
