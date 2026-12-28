/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file vram_pic.h
 * @brief Obrázek pro VRAM MZ-800 mimo stroj: roviny, režim, paleta a border; soubor JSON, převod z bodů RGBA a text ASM / hex.
 *
 * Čistý modul bez UI a bez globálního stavu emulátoru. Roviny leží tak, jak je kreslí GDG bez HW
 * scrollu. Dekódování a kódování PNG dělá volající.
 *
 * @par Vlákna
 * Funkce nemají stav; smí je volat kterékoli vlákno nad daty, která mu patří.
 */

#ifndef VRAM_PIC_H
#define VRAM_PIC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "libs/vram_sim/vram_sim.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Hodnota členu `format` souboru obrázku. */
#define VRAM_PIC_FORMAT "mz800emu-vram-picture"
/** @brief Verze formátu, kterou modul zapisuje a nejvyšší, kterou čte. */
#define VRAM_PIC_VERSION 1
/** @brief Hodnota členu `machine`. */
#define VRAM_PIC_MACHINE "MZ-800"
/** @brief Největší šířka i výška převáděného obrázku v bodech. */
#define VRAM_PIC_SRC_MAX 4096
/** @brief Největší přijatá délka textu souboru v bajtech. */
#define VRAM_PIC_FILE_MAX (1024u * 1024u)

/**
 * @brief Obrázek.
 *
 * Invariant: `plane_mask` je 03h (I, II), 0Ch (III, IV) nebo 0Fh; roviny mimo masku nemají význam.
 */
typedef struct st_VRAM_PIC {
    uint8_t plane[4][VRAM_SIM_PLANE_SIZE]; /**< roviny I až IV */
    uint8_t plane_mask;                    /**< roviny, které obrázek nese (bity 0..3) */
    uint8_t dmd;                           /**< režim DMD 0..15 */
    st_VRAM_SIM_PALETTE palette;           /**< PLT0 až PLT3 a PALGRP */
    uint8_t border;                        /**< barva borderu 0..15 */
} st_VRAM_PIC;

/** @brief Výsledek čtení souboru obrázku. */
typedef enum en_VRAM_PIC_ERR {
    VRAM_PIC_OK = 0,       /**< načteno */
    VRAM_PIC_ERR_FORMAT,   /**< není to soubor obrázku (JSON, `format`, `version`, `machine`, příliš dlouhý text) */
    VRAM_PIC_ERR_VERSION,  /**< novější verze formátu */
    VRAM_PIC_ERR_DATA      /**< chybí povinný člen, nebo má neplatnou hodnotu */
} en_VRAM_PIC_ERR;

/**
 * @brief Roviny, ze kterých režim kreslí (včetně textu MZ-700, který je v rovinách I a II).
 * @param dmd Režim 0..15.
 * @return 03h, 0Ch nebo 0Fh.
 */
unsigned vram_pic_mode_planes(int dmd);

/**
 * @brief Složí text souboru obrázku (JSON, UTF-8, odsazení 2 mezery).
 *
 * Obrázek jen s rovinami III a IV nemá člen `I` ani `II`.
 *
 * @param p Obrázek; nesmí být NULL.
 * @return Text ukončený nulou, uvolnit g_free().
 */
char *vram_pic_to_json(const st_VRAM_PIC *p);

/**
 * @brief Přečte text souboru obrázku.
 *
 * Neznámé členy se ignorují. Roviny musí tvořit platnou `plane_mask` a pokrýt roviny režimu.
 *
 * @param text Text. @param len Délka v bajtech.
 * @param[out] out Obrázek; při chybě beze změny. Nesmí být NULL.
 * @return Výsledek.
 */
en_VRAM_PIC_ERR vram_pic_from_json(const char *text, size_t len, st_VRAM_PIC *out);

/** @brief Volby převodu z bodů RGBA. */
typedef struct st_VRAM_PIC_CONVERT {
    int dmd;                     /**< cílový režim: 0, 1, 2, 4, 5 nebo 6 */
    bool best_palette;           /**< true = vybrat barvy podle obrázku, false = použít `palette` */
    st_VRAM_SIM_PALETTE palette; /**< paleta; s `best_palette` z ní zůstanou jen položky, které režim nepoužívá */
    uint8_t border;              /**< border výsledku */
    uint32_t rgb[16];            /**< barvy 0xRRGGBB podle IGRB */
} st_VRAM_PIC_CONVERT;

/**
 * @brief Převede obrázek RGBA do režimu MZ-800 (nejbližší barva, bez ditheringu).
 *
 * Rozměry 320 nebo 640 na 200 nebo 400 bodů vyplní celou plochu. Jiný obrázek se zmenší nebo zvětší
 * se zachovaným poměrem stran (plocha stroje je 640 x 400 čtvercových bodů) a zarovná na střed; okolí
 * je černé. Zmenšení průměruje body, zvětšení je opakuje. Průhlednost se skládá na černou.
 *
 * Výběr palety hledá 2 nebo 4 z 16 barev s nejmenší celkovou odchylkou; položky jsou vzestupně podle
 * IGRB. V režimu se 16 barvami dá paletu, ve které má každý kód svou barvu.
 *
 * @param rgba   Body R, G, B, A, řádky těsně za sebou.
 * @param w      Šířka 1 až @ref VRAM_PIC_SRC_MAX. @param h Výška, stejné meze.
 * @param c      Volby; nesmí být NULL.
 * @param[out] out Obrázek; při chybě beze změny. Nesmí být NULL. Bajty rovin za obrazem jsou 0.
 * @param[out] exact Smí být NULL; true = každý bod výsledku má přesně barvu zdroje.
 * @return false = neplatný rozměr, režim nebo ukazatel.
 */
bool vram_pic_from_rgba(const uint8_t *rgba, int w, int h, const st_VRAM_PIC_CONVERT *c, st_VRAM_PIC *out, bool *exact);

/**
 * @brief Zapíše kódy bodů do rovin obrázku podle jeho režimu (bez HW scrollu).
 * @param p     Obrázek v grafickém režimu; mění se jen roviny, ze kterých režim kreslí.
 * @param codes `šířka * 200` kódů (šířka 320 nebo 640 podle režimu).
 */
void vram_pic_put_codes(st_VRAM_PIC *p, const uint8_t *codes);

/** @brief Formát textového exportu. */
typedef enum en_VRAM_PIC_TEXT {
    VRAM_PIC_TEXT_ASM = 0, /**< zdroj ASM: návěští, hodnoty pro porty 0CEh, 0F0h a 06CFh, řádky `DB` */
    VRAM_PIC_TEXT_HEX      /**< hex: offset v bloku a bajty */
} en_VRAM_PIC_TEXT;

/**
 * @brief Text s bajty obrazu v pořadí, v jakém je vidí CPU od adresy 8000h.
 *
 * Režimy 320x200: jeden blok 8000 bajtů na rovinu. Režimy 640x200: jeden blok 16000 bajtů na dvojici
 * rovin (sudé bajty z I nebo III, liché z II nebo IV). Bajty za obrazem (192 na rovinu) v textu nejsou.
 * Řádky končí LF.
 *
 * @param p     Obrázek v grafickém režimu (DMD 0..7).
 * @param fmt   Formát.
 * @param label Základ návěští ASM; jen písmena, číslice a '_'. NULL = "picture".
 * @return Text ukončený nulou, uvolnit g_free(); NULL u režimu MZ-700.
 */
char *vram_pic_export_text(const st_VRAM_PIC *p, en_VRAM_PIC_TEXT fmt, const char *label);

#ifdef __cplusplus
}
#endif

#endif /* VRAM_PIC_H */
