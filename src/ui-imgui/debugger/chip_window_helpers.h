/**
 * @file chip_window_helpers.h
 * @brief Sdílená bublina řádku a text ochrany médií oken stavu čipů a zařízení v debuggeru.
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

#include <stddef.h>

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

/**
 * @brief Text ochrany média proti zápisu: výsledný stav a v závorce důvody.
 *
 * Například "no", "yes (user)", "yes (user, input replay)". Důvody se uvádějí
 * i u stavu "no", pokud je volající předá.
 *
 * @param readonly Výsledná ochrana.
 * @param own      Přeložený vlastní důvod ("user", "file system", ...), NULL = žádný.
 * @param own2     Druhý vlastní důvod, NULL = žádný.
 * @param replay   Médium chrání přehrání záznamu vstupů do resetu od uživatele.
 * @param[out] buf Výstup, vždy ukončený nulou.
 * @param size     Velikost výstupu v bajtech (> 0).
 */
void chip_protection_text(bool readonly, const char *own, const char *own2, bool replay, char *buf, size_t size);

#endif /* __cplusplus */

#endif /* CHIP_WINDOW_HELPERS_H */
