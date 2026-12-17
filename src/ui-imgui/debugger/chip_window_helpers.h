/**
 * @file chip_window_helpers.h
 * @brief Sdílená bublina řádku oken stavu čipů a zařízení v debuggeru.
 *
 * chip_tooltip() ukáže bublinu s popisem údaje a s interním názvem
 * proměnné. Používají ji okna stavu postavená na prvcích
 * `uikit/ui_chip.h`: CTC, PPI, Z80 PIO, PSG, GDG, FDC, QDisk, Memory Disk,
 * IDE8 a GIDE.
 *
 * License: GPLv3.
 */

#ifndef CHIP_WINDOW_HELPERS_H
#define CHIP_WINDOW_HELPERS_H

#ifdef __cplusplus

/**
 * @brief Bublina řádku okna stavu čipu: popis údaje a pod ním interní název proměnné.
 *
 * Řádky oken stavu čipu nesou lidské popisky; název pole struktury nebo
 * proměnné jádra, podle kterého se údaj hledá ve zdrojovém kódu, zůstává
 * v bublině. Text se zalamuje jako u ui_tooltip().
 *
 * @param text     Přeložený popis údaje; NULL nebo prázdný = jen interní název.
 * @param internal Interní název (nepřekládá se); NULL nebo prázdný = jen popis.
 *
 * @pre Uvnitř okna, hned po prvku, ke kterému bublina patří (jméno řádku).
 */
void chip_tooltip(const char *text, const char *internal);

#endif /* __cplusplus */

#endif /* CHIP_WINDOW_HELPERS_H */
