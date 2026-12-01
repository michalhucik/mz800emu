/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file mz1500_pcg_screen.h
 * @brief Mapa obrazovky MZ-1500 pro okno PCG Editor: skládání 40 x 25 buněk textu a PCG, údaje o buňce
 *        a popis breakpointu na zápis do znaku a do buňky.
 *
 * Čisté jádro bez závislosti na emulátoru (jen `<stdint.h>`, `<stdbool.h>`, `<stddef.h>`
 * a modul mz1500_pcg_view.h): nečte globály jádra, nealokuje a nemá podmínky na `MZARCH`,
 * takže se dá testovat jako STANDALONE i v testech přeložených pro MZ-800.
 *
 * Pravidlo skládání bodu je opsané z hlavičky vykreslovače `mz1500_framebuffer.c`
 * (změřeno na stroji 2026-11-30):
 *  - VRAM 0D000h až 0DFFFh: 000h-3FFh kód znaku CG-ROM, 400h-7FFh dolních 8 bitů kódu PCG,
 *    800h-0BFFh atribut (bit 7 sada CG-ROM, bity 6-4 popředí, bity 2-0 pozadí),
 *    0C00h-0FFFh bity 7, 6 = bity 9, 8 kódu PCG, bit 3 = PCG v buňce povoleno;
 *  - t = bod znaku svítí ? popředí : pozadí (bod textu: `cgrom[((attr & 0x80) << 4) | kód * 8 + řádek]`,
 *    **levý bod textu je bit 0**);
 *  - p = (bit 0 portu 0F0h a bit 3 bajtu na 0DC00h) ? index PCG : 0 (levý bod PCG je bit 7);
 *  - bit 1 portu 0F0h = 0: i = bod znaku svítí ? popředí : (p != 0 ? p : pozadí);
 *  - bit 1 portu 0F0h = 1: i = p != 0 ? p : t;
 *  - barva = paleta[i].
 * Obrazovka má 40 x 25 buněk, buňka i = řádek * 40 + sloupec, bez posunu obrazu; zbylých
 * 24 buněk 1024 B VRAM se nezobrazuje.
 *
 * Mapa ukazuje stav v jednom okamžiku: vykreslovač bere paletu po řádcích obrazu, takže
 * změnu palety nebo portu 0F0h uprostřed snímku mapa neukáže.
 *
 * Shodu s vykreslovačem hlídá e2e test `mcp_mz1500_pcg_colors`; jednotkový test
 * `pcg1500_screen` porovnává modul s týmž pravidlem (referenční funkce opsaná z e2e testu).
 *
 * @par Vlákna
 * Funkce nemají stav ani synchronizaci; jsou reentrantní a smí je volat kterékoli
 * vlákno nad daty, která mu patří.
 */

#ifndef MZ1500_PCG_SCREEN_H
#define MZ1500_PCG_SCREEN_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#include "mz1500_pcg_view.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Počet sloupců buněk obrazovky. */
#define MZ1500_SCREEN_COLS 40
/** @brief Počet řádků buněk obrazovky. */
#define MZ1500_SCREEN_ROWS 25
/** @brief Šířka mapy v bodech (jeden bod mapy na bod znaku). */
#define MZ1500_SCREEN_W    320
/** @brief Výška mapy v bodech. */
#define MZ1500_SCREEN_H    200
/** @brief Velikost CG-ROM v bajtech: dvě sady po 256 znacích po 8 řádcích, sada 2 od 800h. */
#define MZ1500_CGROM_SIZE  4096
/** @brief Hodnota bodu mapy bez barvy (jen ve vrstvě @ref PCG_SCREEN_LAYERS_PCG). */
#define PCG_SCREEN_TRANSPARENT 0xFF

/** @brief Které vrstvy mapa skládá. */
typedef enum en_PCG_SCREEN_LAYERS {
    PCG_SCREEN_LAYERS_ALL = 0,  /**< pravidlo stroje (text a PCG podle portu 0F0h) */
    PCG_SCREEN_LAYERS_PCG,      /**< jen PCG: bod buňky s bitem 3 a indexem != 0 má barvu indexu, jinak je průhledný; bez ohledu na bit 0 portu 0F0h */
    PCG_SCREEN_LAYERS_TEXT      /**< jen text: t = bod znaku svítí ? popředí : pozadí */
} en_PCG_SCREEN_LAYERS;

/**
 * @brief Zdroj dat mapy: kopie rovin, VRAM, CG-ROM a portů, které dodá volající.
 *
 * Všechny ukazatele musí být platné (ne NULL) po celou dobu volání funkce modulu; modul je
 * jen čte a nepamatuje si je. Pole VRAM mají 1024 bajtů (buňky 1000 až 1023 se nečtou).
 */
typedef struct st_PCG_SCREEN_SRC {
    const uint8_t (*plane)[MZ1500_PCG_PLANE_SIZE]; /**< tři roviny PCG (modrá, červená, zelená) */
    const uint8_t *vram_text;   /**< 1024 B: kód znaku CG-ROM (0D000h) */
    const uint8_t *vram_attr;   /**< 1024 B: atribut (0D800h) */
    const uint8_t *vram_code;   /**< 1024 B: dolních 8 bitů kódu PCG (0D400h) */
    const uint8_t *vram_hi;     /**< 1024 B: PCGHI (0DC00h): bity 7, 6 = bity 9, 8 kódu, bit 3 = PCG povoleno */
    const uint8_t *cgrom;       /**< @ref MZ1500_CGROM_SIZE bajtů CG-ROM */
    const uint8_t *palette;     /**< 8 položek palety (port 0F1h), barvy 0 až 7 (vyšší bity se odříznou) */
    uint8_t dmd;                /**< port 0F0h: bit 0 PCG zapnuto, bit 1 priorita PCG nad textem */
} st_PCG_SCREEN_SRC;

/**
 * @brief Složí mapu obrazovky: barvu stroje každého bodu 320 x 200.
 *
 * Bod (x, y) patří buňce (x div 8, y div 8) a bodu znaku (x mod 8, y mod 8). Skládání podle
 * @p layers (viz @ref en_PCG_SCREEN_LAYERS a pravidlo v hlavičce souboru). Výsledný index i
 * (0 až 7) se převede na barvu stroje `palette[i] & 7` při @ref PCG_VIEW_PAL_MACHINE, nebo
 * je barvou sám při @ref PCG_VIEW_PAL_IDENTITY. Čtou se jen buňky 0 až 999.
 *
 * @param src      Zdroj dat; nesmí být NULL, ukazatele uvnitř také ne.
 * @param layers   Vrstvy.
 * @param pal_mode Volba palety.
 * @param[out] out Barva stroje 0 až 7, nebo @ref PCG_SCREEN_TRANSPARENT (jen vrstva PCG);
 *                 přepíše se celé pole. Nesmí být NULL.
 */
void mz1500_pcg_screen_render(const st_PCG_SCREEN_SRC *src, en_PCG_SCREEN_LAYERS layers,
                              en_PCG_VIEW_PALETTE pal_mode, uint8_t out[MZ1500_SCREEN_H][MZ1500_SCREEN_W]);

/**
 * @brief Převede barvy stroje mapy na RGBA.
 *
 * Barva c (0 až 7) dá `color_rgb[mz1500_pcg_view_color_to_igrb(c)]` s alfou 255;
 * @ref PCG_SCREEN_TRANSPARENT (a jiná hodnota nad 7) dá {0, 0, 0, 0}.
 *
 * @param colors    Barvy stroje z mz1500_pcg_screen_render(); nesmí být NULL.
 * @param color_rgb Tabulka barev displeje, 16 položek 0x00RRGGBB; nesmí být NULL.
 * @param[out] dst  Levý horní bod cílového bufferu (bajty R, G, B, A); volající zaručí
 *                  @ref MZ1500_SCREEN_H řádků po aspoň 320 * 4 bajtech. Nesmí být NULL.
 * @param stride    Délka řádku cílového bufferu v bajtech (aspoň 1280).
 */
void mz1500_pcg_screen_to_rgba(const uint8_t colors[MZ1500_SCREEN_H][MZ1500_SCREEN_W],
                               const uint32_t color_rgb[16], uint8_t *dst, size_t stride);

/**
 * @brief Údaje o jedné buňce obrazovky.
 *
 * Invarianty: `cell = row * 40 + col`, `cell < 1000`; `fg`, `bg` 0 až 7; `pcg_code` 0 až 3FFh.
 */
typedef struct st_PCG_SCREEN_CELL {
    unsigned cell;              /**< index buňky 0 až 999 */
    unsigned col;               /**< sloupec 0 až 39 */
    unsigned row;               /**< řádek 0 až 24 */
    uint8_t text_code;          /**< bajt na 0D000h + cell (kód znaku CG-ROM) */
    uint8_t attr;               /**< bajt na 0D800h + cell (atribut) */
    unsigned fg;                /**< popředí: bity 6-4 atributu */
    unsigned bg;                /**< pozadí: bity 2-0 atributu */
    bool text_set2;             /**< bit 7 atributu: znak ze sady 2 CG-ROM (od 800h) */
    bool pcg_enabled;           /**< bit 3 bajtu na 0DC00h + cell: PCG v buňce povoleno */
    unsigned pcg_code;          /**< `((hi & 0xC0) << 2) | code`; vyplněný i bez povolení PCG */
} st_PCG_SCREEN_CELL;

/**
 * @brief Údaje o buňce obrazovky.
 *
 * @param src  Zdroj dat; nesmí být NULL (čtou se jen pole VRAM).
 * @param cell Index buňky 0 až 999.
 * @param[out] out Údaje; nesmí být NULL. Při neúspěchu se nemění.
 * @return false pro `cell >= 1000` (buňka se nezobrazuje); jinak true.
 */
bool mz1500_pcg_screen_cell(const st_PCG_SCREEN_SRC *src, unsigned cell, st_PCG_SCREEN_CELL *out);

/* ===== Popis breakpointu na zápis do znaku a do buňky ===== */

/** @brief Zóna breakpointu: kdy se adresa sběrnice počítá. */
typedef enum en_PCG_BP_ZONE {
    PCG_BP_ZONE_PCG = 0,  /**< jen když je na adrese namapovaná kterákoli rovina PCG (zóna debuggeru PCG) */
    PCG_BP_ZONE_VRAM      /**< jen když je na 0D000h namapovaná VRAM (zóna debuggeru VRAM_FB) */
} en_PCG_BP_ZONE;

/**
 * @brief Popis breakpointu zápisu procesoru (MEM_W) nad adresou sběrnice.
 *
 * Invarianty: při `use_mask == false` je `addr <= addr_end` a `mask` nemá význam; při
 * `use_mask == true` platí shoda `(x & mask) == (addr & mask)` a `addr_end` nemá význam.
 */
typedef struct st_PCG_BP_SPEC {
    uint16_t addr;       /**< adresa sběrnice (u rozsahu dolní mez) */
    uint16_t addr_end;   /**< horní mez rozsahu včetně (jen při `use_mask == false`) */
    uint16_t mask;       /**< maska porovnání (jen při `use_mask == true`) */
    bool use_mask;       /**< false = rozsah addr .. addr_end, true = shoda pod maskou */
    en_PCG_BP_ZONE zone; /**< zóna */
} st_PCG_BP_SPEC;

/**
 * @brief Breakpoint na zápis procesoru do znaku PCG.
 *
 * Rozsah 0D000h + 8 * kód až + 7 se zónou PCG. Tři roviny PCG sdílejí v okně 0D000h až
 * 0EFFFh tytéž adresy sběrnice (rovinu vybírá port 0E5h) a zóna PCG platí pro kteroukoli
 * namapovanou rovinu, takže jeden breakpoint chytí zápis do kteréhokoli z 24 bajtů znaku;
 * rovinu zvlášť vybrat nejde. Zápis na tytéž adresy při VRAM nebo CG-ROM v okně se nepočítá.
 *
 * @param code Kód znaku 0 až 3FFh.
 * @param[out] out Popis; nesmí být NULL. Při neúspěchu se nemění.
 * @return false pro `code > 3FFh`.
 */
bool mz1500_pcg_screen_bp_char(unsigned code, st_PCG_BP_SPEC *out);

/**
 * @brief Breakpoint na zápis procesoru do kódu PCG buňky obrazovky.
 *
 * Adresa 0D400h + buňka s maskou 0F7FFh a zónou VRAM: maska vynechá bit 11, takže shodu dá
 * zápis do 0D400h + buňka (bity 7 až 0 kódu PCG) i do 0DC00h + buňka (bity 9 a 8 kódu
 * a povolení PCG), ne však zápis do textu (0D000h + buňka) ani do atributu (0D800h + buňka).
 *
 * @param cell Index buňky 0 až 999.
 * @param[out] out Popis; nesmí být NULL. Při neúspěchu se nemění.
 * @return false pro `cell >= 1000`.
 */
bool mz1500_pcg_screen_bp_cell(unsigned cell, st_PCG_BP_SPEC *out);

#ifdef __cplusplus
}
#endif

#endif /* MZ1500_PCG_SCREEN_H */
