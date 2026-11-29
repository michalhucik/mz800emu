/**
 * @file   dasm_window_logic.h
 * @brief  Logika okna Disassembler bez ImGui: přípona cesty uložení a porovnání voleb polí s vypsaným výpisem.
 *
 * Okno Disassembler vypisuje rozsah adres na vyžádání (Disassemble, F5).
 * Pole From a To a volby zdrojů (Symbols, Heatmap data) se mezitím smí
 * měnit; výpis tím zastará. Okno si proto pamatuje, s jakými volbami výpis
 * vznikl (st_DASM_LISTING_PARAMS), a dasm_listing_changes() řekne, co se od
 * té doby v polích změnilo (pruh upozornění nad výpisem).
 *
 * dasm_path_default_ext() doplní příponu cesty uložení jen tehdy, když jméno
 * souboru žádnou nemá; příponu, kterou uživatel zvolil (".txt"), nemění.
 *
 * Funkce tohoto modulu nevolají ImGui a nečtou globální stav; dají se
 * zkoušet samostatně (tests/ui/test_d10a_windows.cpp).
 *
 * @par Vlákna
 * Bez omezení (čisté funkce).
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

#ifndef DASM_WINDOW_LOGIC_H
#define DASM_WINDOW_LOGIC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Volby, se kterými vznikl výpis (nebo které právě drží pole okna).
 *
 * Invarianty: žádné (dvojice from > to je dovolená a znamená neplatný
 * rozsah; výpis s ní nevznikne).
 */
typedef struct {
    uint16_t from;   /**< Počáteční adresa rozsahu (včetně). */
    uint16_t to;     /**< Koncová adresa rozsahu (včetně). */
    bool use_symdb;  /**< Návěští a jména z databáze symbolů (štítek Symbols). */
    bool use_cdl;    /**< Data heatmapy pro rozlišení kódu a dat (štítek Heatmap data). */
} st_DASM_LISTING_PARAMS;

/** @brief Co se v polích okna změnilo proti vypsanému výpisu (bitová maska, výsledek dasm_listing_changes()). */
typedef enum {
    DASM_CHANGED_NONE = 0,         /**< Pole odpovídají výpisu. */
    DASM_CHANGED_RANGE = 1u << 0,  /**< Jiný From nebo To. */
    DASM_CHANGED_SOURCES = 1u << 1 /**< Jiná volba Symbols nebo Heatmap data. */
} en_DASM_CHANGED;

/**
 * @brief Porovná volby polí okna s volbami, se kterými vznikl vypsaný výpis.
 *
 * @param shown  Volby vypsaného výpisu; NULL = nic vypsáno (výsledek DASM_CHANGED_NONE:
 *               bez výpisu není co označit za zastaralé).
 * @param fields Současné volby polí; NULL = DASM_CHANGED_NONE.
 * @return Bitová maska en_DASM_CHANGED.
 */
unsigned dasm_listing_changes(const st_DASM_LISTING_PARAMS *shown, const st_DASM_LISTING_PARAMS *fields);

/**
 * @brief Doplní příponu @p ext na konec cesty, když jméno souboru žádnou příponu nemá.
 *
 * Jméno souboru je část cesty za posledním '/' nebo '\\'. Přípona je tečka
 * následovaná aspoň jedním znakem, která není prvním znakem jména (".profile"
 * je jméno bez přípony). Jméno, které končí tečkou ("disasm."), dostane
 * příponu bez zdvojené tečky ("disasm.asm"). Cesta s příponou, ať je
 * jakákoli (".txt", ".ASM"), zůstane beze změny. Prázdná cesta zůstane
 * prázdná (uložení s prázdnou cestou okno nedovolí).
 *
 * @param[in,out] path Cesta (UTF-8, ukončená nulou); mění se na místě. NULL = nic.
 * @param path_size Velikost bufferu @p path v bajtech.
 * @param ext       Přípona včetně tečky (".asm", ".s"); NULL nebo prázdná = nic.
 * @return true = cesta má po návratu příponu (měla ji, nebo byla doplněna);
 *         false = cesta je prázdná, nebo se přípona do bufferu nevešla (cesta se pak nemění).
 */
bool dasm_path_default_ext(char *path, size_t path_size, const char *ext);

#ifdef __cplusplus
}
#endif

#endif /* DASM_WINDOW_LOGIC_H */
