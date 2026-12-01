/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file mz1500_pcg_file.c
 * @brief Soubory sady znaků PCG MZ-1500 pro okno PCG Editor (viz mz1500_pcg_file.h).
 *
 * Načtení PNG jde dvěma průchody: první ověří všechny body (a najde první vadný), druhý
 * teprve skládá znaky; roviny se tak při chybě nemění a modul nepotřebuje buffer indexů
 * celého obrázku.
 *
 * Soubor nesmí mít podmínky na `MZARCH` ani vkládat hlavičky jádra: testy se překládají
 * s `MZARCH=800` a modul si přikládají výčtem zdrojů.
 *
 * @par Vlákna
 * Bez stavu, reentrantní.
 */

#include <string.h>

#include "mz1500_pcg_file.h"

/** @brief Největší kód znaku. */
#define PCG_FILE_CODE_MAX 0x3FFu
/** @brief Počet znaků v řádku obrázku PNG. */
#define PCG_FILE_PNG_COLS 32u


/* ===== BIN ===== */

bool mz1500_pcg_file_bin_save(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], en_PCG_FILE_FORMAT fmt,
                              unsigned from, unsigned count, uint8_t *out, size_t out_size)
{
    if (from > PCG_FILE_CODE_MAX || count == 0 || from + count > MZ1500_PCG_CHARS) return false;
    if (fmt != PCG_FILE_BIN_PLANES && fmt != PCG_FILE_BIN_CHARS) return false;
    if (out_size < (size_t)count * PCG_EDIT_CHAR_BYTES) return false;

    if (fmt == PCG_FILE_BIN_PLANES) {
        for (unsigned p = 0; p < 3; p++) memcpy(out + (size_t)p * count * 8u, &plane[p][from * 8u], (size_t)count * 8u);
    } else {
        for (unsigned i = 0; i < count; i++) mz1500_pcg_edit_char_get(plane, from + i, out + (size_t)i * PCG_EDIT_CHAR_BYTES);
    }
    return true;
}


en_PCG_FILE_ERR mz1500_pcg_file_bin_load(const uint8_t *data, size_t len, en_PCG_FILE_FORMAT fmt, unsigned from,
                                         uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], unsigned *count, st_PCG_EDIT_SET *changed)
{
    if (count) *count = 0;
    if (data == NULL || len == 0) return PCG_FILE_ERR_EMPTY;
    if (fmt != PCG_FILE_BIN_PLANES && fmt != PCG_FILE_BIN_CHARS) return PCG_FILE_ERR_SIZE;
    if (len % PCG_EDIT_CHAR_BYTES != 0 || len > PCG_FILE_BIN_MAX) return PCG_FILE_ERR_SIZE;
    const unsigned n = (unsigned)(len / PCG_EDIT_CHAR_BYTES);
    if (from > PCG_FILE_CODE_MAX || from + n > MZ1500_PCG_CHARS) return PCG_FILE_ERR_RANGE;

    uint8_t b[PCG_EDIT_CHAR_BYTES];
    for (unsigned i = 0; i < n; i++) {
        if (fmt == PCG_FILE_BIN_PLANES) {
            /* blok roviny p začíná na p * n * 8, znak i v něm na i * 8 */
            for (unsigned p = 0; p < 3; p++) memcpy(&b[p * 8u], data + (size_t)p * n * 8u + (size_t)i * 8u, 8);
        } else {
            memcpy(b, data + (size_t)i * PCG_EDIT_CHAR_BYTES, PCG_EDIT_CHAR_BYTES);
        }
        mz1500_pcg_edit_char_set(plane, from + i, b, changed);
    }
    if (count) *count = n;
    return PCG_FILE_OK;
}


/* ===== PNG ===== */

/**
 * @brief Index bodu obrázku podle pravidla barev (mz1500_pcg_file_png_load()).
 * @param px      Bod R, G, B, A.
 * @param colors  Barvy indexů.
 * @param[out] idx Index 0 až 7 (platí při PCG_FILE_OK).
 * @param[out] ia  U PCG_FILE_ERR_PNG_AMBIGUOUS nižší index.
 * @param[out] ib  U PCG_FILE_ERR_PNG_AMBIGUOUS vyšší index.
 * @return PCG_FILE_OK, nebo chyba bodu (ALPHA, COLOR, AMBIGUOUS).
 */
static en_PCG_FILE_ERR png_index(const uint8_t px[4], const uint8_t colors[8][4], unsigned *idx, unsigned *ia, unsigned *ib)
{
    if (px[3] == 0) {
        *idx = 0;
        return PCG_FILE_OK;
    }
    if (px[3] != 255) return PCG_FILE_ERR_PNG_ALPHA;

    unsigned found[2];
    unsigned n = 0;
    /* neprůhledná černá je kandidátem na index 0 */
    if (px[0] == 0 && px[1] == 0 && px[2] == 0) found[n++] = 0;
    for (unsigned i = 1; i < 8 && n < 2; i++) {
        if (colors[i][0] == px[0] && colors[i][1] == px[1] && colors[i][2] == px[2]) found[n++] = i;
    }
    if (n == 0) return PCG_FILE_ERR_PNG_COLOR;
    if (n > 1) {
        *ia = found[0];
        *ib = found[1];
        return PCG_FILE_ERR_PNG_AMBIGUOUS;
    }
    *idx = found[0];
    return PCG_FILE_OK;
}


en_PCG_FILE_ERR mz1500_pcg_file_png_load(const uint8_t *rgba, unsigned w, unsigned h, size_t stride,
                                         const uint8_t colors[8][4], uint8_t plane[3][MZ1500_PCG_PLANE_SIZE],
                                         st_PCG_EDIT_SET *changed, st_PCG_FILE_PNG_INFO *info)
{
    if (info) memset(info, 0, sizeof(*info));
    if (w != PCG_FILE_PNG_W || h < 8 || h > PCG_FILE_PNG_H_MAX || h % 8 != 0 || stride < (size_t)w * 4u)
        return PCG_FILE_ERR_PNG_SIZE;

    /* průchod 1: první vadný bod po řádcích */
    for (unsigned y = 0; y < h; y++) {
        const uint8_t *row = rgba + (size_t)y * stride;
        for (unsigned x = 0; x < w; x++) {
            unsigned idx = 0, ia = 0, ib = 0;
            const en_PCG_FILE_ERR e = png_index(row + (size_t)x * 4u, colors, &idx, &ia, &ib);
            if (e == PCG_FILE_OK) continue;
            if (info) {
                info->x = x;
                info->y = y;
                memcpy(info->rgba, row + (size_t)x * 4u, 4);
                if (e == PCG_FILE_ERR_PNG_AMBIGUOUS) {
                    info->idx_a = ia;
                    info->idx_b = ib;
                }
            }
            return e;
        }
    }

    /* průchod 2: znak c na pozici (c % 32, c / 32), levý bod bit 7 */
    const unsigned rows = h / 8u;
    for (unsigned r = 0; r < rows; r++) {
        for (unsigned c = 0; c < PCG_FILE_PNG_COLS; c++) {
            uint8_t b[PCG_EDIT_CHAR_BYTES];
            memset(b, 0, sizeof(b));
            for (unsigned yy = 0; yy < 8; yy++) {
                const uint8_t *row = rgba + (size_t)(r * 8u + yy) * stride + (size_t)c * 8u * 4u;
                for (unsigned xx = 0; xx < 8; xx++) {
                    unsigned idx = 0, ia = 0, ib = 0;
                    (void)png_index(row + (size_t)xx * 4u, colors, &idx, &ia, &ib);
                    const uint8_t bit = (uint8_t)(0x80u >> xx);
                    for (unsigned p = 0; p < 3; p++) {
                        if (idx & (1u << p)) b[p * 8u + yy] |= bit;
                    }
                }
            }
            mz1500_pcg_edit_char_set(plane, r * PCG_FILE_PNG_COLS + c, b, changed);
        }
    }
    if (info) info->chars = rows * PCG_FILE_PNG_COLS;
    return PCG_FILE_OK;
}
