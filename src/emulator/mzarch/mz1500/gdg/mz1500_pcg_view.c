/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file mz1500_pcg_view.c
 * @brief Dekódování PCG MZ-1500 pro prohlížeč (viz mz1500_pcg_view.h).
 *
 * Pravidla jsou opsaná z vykreslovače `mz1500_framebuffer.c` (index bodu, levý bod
 * = bit 7, kód znaku z PCGHI a PCGLO, průhledný index 0, barva přes paletu a mapu
 * {0, 9..15}). Vykreslovač se nemění a modul ho nevolá; shodu hlídají testy
 * `pcg1500_view` (jednotkový) a `mcp_mz1500_pcg_colors` (e2e proti obrazu emulátoru).
 *
 * Rozvržení archu (úseky s pravidlem bloku) se sestavuje do tabulek pozice <-> kód
 * (mz1500_pcg_view_arrange_build()); dotazy nad archem pak jen čtou tabulky.
 * Pravidlo bloku úseku umí modul navrhnout z obsahu obrazovky podle rozdílů kódů
 * sousedních buněk (mz1500_pcg_view_suggest_rule()) a návrh použít na úsek, včetně vyčlenění
 * struktury do vlastního úseku (mz1500_pcg_view_layout_apply_suggest()).
 *
 * Soubor nesmí mít podmínky na `MZARCH` ani vkládat hlavičky jádra: testy se
 * překládají s `MZARCH=800` a modul si přikládají výčtem zdrojů.
 *
 * @par Vlákna
 * Bez stavu, reentrantní.
 */

#include <stdio.h>
#include <string.h>

#include "mz1500_pcg_view.h"

/**
 * @brief Barva stroje 0 až 7 -> hodnota IGRB (index tabulky barev displeje).
 *
 * Kopie `c_MZ700_COLORMAP` z `mz1500_framebuffer.c` (kopie místo společné hlavičky, aby se
 * vykreslovač na horké cestě neměnil; shodu hlídají testy). Kdo mapu změní, musí změnit obě místa
 * i literály RGB v testech `test_pcg1500_view.c` a `test_mz1500_pcg_colors.py`.
 */
static const uint8_t c_PCG_VIEW_COLOR_TO_IGRB[8] = {0, 9, 10, 11, 12, 13, 14, 15};


uint8_t mz1500_pcg_view_pixel_index(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE],
                                    unsigned code, unsigned x, unsigned y)
{
    const size_t addr = (size_t)(code & 0x3FFu) * 8u + (y & 7u);
    const unsigned shift = 7u - (x & 7u);
    return (uint8_t)(((plane[0][addr] >> shift) & 1u) |
                     (((plane[1][addr] >> shift) & 1u) << 1) |
                     (((plane[2][addr] >> shift) & 1u) << 2));
}


uint8_t mz1500_pcg_view_color_to_igrb(unsigned color)
{
    return c_PCG_VIEW_COLOR_TO_IGRB[color & 7u];
}


void mz1500_pcg_view_colors(const uint8_t palette[8], const uint32_t color_rgb[16],
                            en_PCG_VIEW_PLANES planes, en_PCG_VIEW_PALETTE pal_mode,
                            uint8_t out_rgba[8][4])
{
    const bool use_palette = (planes == PCG_VIEW_COLOR) && (pal_mode == PCG_VIEW_PAL_MACHINE);

    /* index 0 je průhledný vždy (vykreslovač pod ním ukazuje text) */
    out_rgba[0][0] = 0;
    out_rgba[0][1] = 0;
    out_rgba[0][2] = 0;
    out_rgba[0][3] = 0;

    for (unsigned i = 1; i < 8; i++) {
        const unsigned color = use_palette ? (unsigned)(palette[i] & 7u) : i;
        const uint32_t c = color_rgb[c_PCG_VIEW_COLOR_TO_IGRB[color]];
        out_rgba[i][0] = (uint8_t)((c >> 16) & 0xFFu);
        out_rgba[i][1] = (uint8_t)((c >> 8) & 0xFFu);
        out_rgba[i][2] = (uint8_t)(c & 0xFFu);
        out_rgba[i][3] = 0xFF;
    }
}


void mz1500_pcg_view_render_char(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], unsigned code,
                                 en_PCG_VIEW_PLANES planes, const uint8_t colors[8][4],
                                 uint8_t *dst, size_t stride)
{
    const size_t base = (size_t)(code & 0x3FFu) * 8u;

    for (unsigned y = 0; y < 8; y++) {
        uint8_t *row = dst + (size_t)y * stride;
        const uint8_t b0 = plane[0][base + y];
        const uint8_t b1 = plane[1][base + y];
        const uint8_t b2 = plane[2][base + y];

        for (unsigned x = 0; x < 8; x++) {
            const unsigned shift = 7u - x;
            unsigned idx;
            switch (planes) {
                case PCG_VIEW_BLUE:
                    idx = ((b0 >> shift) & 1u) ? 1u : 0u;
                    break;
                case PCG_VIEW_RED:
                    idx = ((b1 >> shift) & 1u) ? 2u : 0u;
                    break;
                case PCG_VIEW_GREEN:
                    idx = ((b2 >> shift) & 1u) ? 4u : 0u;
                    break;
                case PCG_VIEW_COLOR:
                default:
                    idx = ((b0 >> shift) & 1u) | (((b1 >> shift) & 1u) << 1) | (((b2 >> shift) & 1u) << 2);
                    break;
            }
            memcpy(row + x * 4u, colors[idx], 4);
        }
    }
}


void mz1500_pcg_view_section_rule(const st_PCG_VIEW_SECTION *s, unsigned *gw, unsigned *gh,
                                  unsigned *step_x, unsigned *step_y)
{
    switch (s->group) {
        case PCG_VIEW_GROUP_2X2_ROWS:
            *gw = 2u, *gh = 2u, *step_x = 1u, *step_y = 2u;
            break;
        case PCG_VIEW_GROUP_2X2_COLS:
            *gw = 2u, *gh = 2u, *step_x = 2u, *step_y = 1u;
            break;
        case PCG_VIEW_GROUP_CUSTOM:
            *gw = s->gw, *gh = s->gh, *step_x = s->step_x, *step_y = s->step_y;
            break;
        case PCG_VIEW_GROUP_NONE:
        default:
            *gw = 1u, *gh = 1u, *step_x = 1u, *step_y = 1u;
            break;
    }
}


/**
 * @brief Je úsek platný sám o sobě (předvolba, rozměr a kroky v mezích, blok nejvýš @p width široký)?
 * @param s     Úsek.
 * @param width Šířka archu.
 * @return true = platný.
 */
static bool pv_section_valid(const st_PCG_VIEW_SECTION *s, unsigned width)
{
    if ((unsigned)s->group > (unsigned)PCG_VIEW_GROUP_CUSTOM) return false;
    unsigned gw, gh, sx, sy;
    mz1500_pcg_view_section_rule(s, &gw, &gh, &sx, &sy);
    if (gw < 1u || gw > PCG_VIEW_BLOCK_W_MAX || gh < 1u || gh > PCG_VIEW_BLOCK_H_MAX) return false;
    if (sx < 1u || sx > PCG_VIEW_STEP_MAX || sy < 1u || sy > PCG_VIEW_STEP_MAX) return false;
    return gw <= width;
}


/**
 * @brief Statické podmínky úseků rozvržení (počet, pořadí a meze `from`, platnost úseků) při dané šířce.
 * @param l     Rozvržení (pole `width` se nečte).
 * @param width Šířka, se kterou se porovná šířka bloků.
 * @return true = úseky jsou platné.
 */
static bool pv_sections_valid(const st_PCG_VIEW_LAYOUT *l, unsigned width)
{
    if (l->nsections < 1u || l->nsections > PCG_VIEW_MAX_SECTIONS) return false;
    if (l->sec[0].from != 0u) return false;
    for (unsigned i = 0; i < l->nsections; i++) {
        if (l->sec[i].from >= MZ1500_PCG_CHARS) return false;
        if (i > 0 && l->sec[i].from <= l->sec[i - 1].from) return false;
        if (!pv_section_valid(&l->sec[i], width)) return false;
    }
    return true;
}


bool mz1500_pcg_view_layout_valid(const st_PCG_VIEW_LAYOUT *l)
{
    if (!l) return false;
    if (l->width < PCG_VIEW_WIDTH_MIN || l->width > PCG_VIEW_WIDTH_MAX) return false;
    return pv_sections_valid(l, l->width);
}


bool mz1500_pcg_view_arrange_build(const st_PCG_VIEW_LAYOUT *l, st_PCG_VIEW_ARRANGE *out)
{
    out->width = 0;
    out->rows = 0;
    out->nsections = 0;
    if (!mz1500_pcg_view_layout_valid(l)) return false;

    const unsigned width = l->width;
    /* kód už má pozici; pole jen pro jedno sestavení (bez globálního stavu) */
    bool placed[MZ1500_PCG_CHARS];
    memset(placed, 0, sizeof(placed));
    for (size_t i = 0; i < PCG_VIEW_ARRANGE_MAX_CELLS; i++) out->code_at[i] = -1;
    memset(out->sec_first_row, 0, sizeof(out->sec_first_row));

    unsigned row = 0; /* první volný řádek archu (začátek dalšího úseku) */
    for (unsigned s = 0; s < l->nsections; s++) {
        unsigned gw, gh, sx, sy;
        mz1500_pcg_view_section_rule(&l->sec[s], &gw, &gh, &sx, &sy);
        const unsigned from = l->sec[s].from;
        const unsigned to = (s + 1u < l->nsections) ? l->sec[s + 1u].from : MZ1500_PCG_CHARS; /* za koncem úseku */
        const unsigned bpr = width / gw;                                                       /* bloků na řadu, >= 1 */
        unsigned nblocks = 0;
        out->sec_first_row[s] = (uint16_t)row;

        for (unsigned b = from; b < to; b++) {
            if (placed[b]) continue;
            /* b je základ nového bloku: další volné místo v řadě bloků */
            const unsigned r0 = row + (nblocks / bpr) * gh;
            const unsigned c0 = (nblocks % bpr) * gw;
            nblocks++;
            for (unsigned dy = 0; dy < gh; dy++) {
                for (unsigned dx = 0; dx < gw; dx++) {
                    const unsigned k = b + dx * sx + dy * sy;
                    if (k >= to || placed[k]) continue; /* mimo úsek nebo už umístěný: buňka prázdná */
                    const unsigned rr = r0 + dy;
                    if (rr >= PCG_VIEW_SHEET_MAX_ROWS) {
                        out->nsections = 0;
                        return false; /* arch by byl vyšší než 512 řádků; out zůstává prázdné (rows = 0) */
                    }
                    const unsigned pos = rr * width + c0 + dx;
                    out->code_at[pos] = (int16_t)k;
                    out->pos_of[k] = (uint16_t)pos;
                    placed[k] = true;
                }
            }
        }
        row += ((nblocks + bpr - 1u) / bpr) * gh;
        if (row > PCG_VIEW_SHEET_MAX_ROWS) return false;
    }

    out->width = width;
    out->rows = row;
    out->nsections = l->nsections;
    return true;
}


void mz1500_pcg_view_layout_simple(st_PCG_VIEW_LAYOUT *l, unsigned width, en_PCG_VIEW_GROUP group)
{
    memset(l, 0, sizeof(*l));
    l->width = width;
    l->nsections = 1;
    if (group != PCG_VIEW_GROUP_2X2_ROWS && group != PCG_VIEW_GROUP_2X2_COLS) group = PCG_VIEW_GROUP_NONE;
    l->sec[0].from = 0;
    l->sec[0].group = group;
    mz1500_pcg_view_section_rule(&l->sec[0], &l->sec[0].gw, &l->sec[0].gh, &l->sec[0].step_x, &l->sec[0].step_y);
}


unsigned mz1500_pcg_view_layout_section_of(const st_PCG_VIEW_LAYOUT *l, unsigned code)
{
    unsigned idx = 0;
    const unsigned n = (l->nsections <= PCG_VIEW_MAX_SECTIONS) ? l->nsections : PCG_VIEW_MAX_SECTIONS;
    for (unsigned i = 1; i < n; i++) {
        if (l->sec[i].from <= code) idx = i;
    }
    return idx;
}


bool mz1500_pcg_view_layout_to_text(const st_PCG_VIEW_LAYOUT *l, char *buf, size_t size)
{
    if (size == 0) return false;
    size_t len = 0;
    buf[0] = 0;
    const unsigned n = (l->nsections <= PCG_VIEW_MAX_SECTIONS) ? l->nsections : PCG_VIEW_MAX_SECTIONS;
    for (unsigned i = 0; i < n; i++) {
        const st_PCG_VIEW_SECTION *s = &l->sec[i];
        char part[40];
        int m;
        const char *sep = i ? ";" : "";
        switch (s->group) {
            case PCG_VIEW_GROUP_2X2_ROWS:
                m = snprintf(part, sizeof(part), "%s%03X:2x2r", sep, s->from & 0xFFFu);
                break;
            case PCG_VIEW_GROUP_2X2_COLS:
                m = snprintf(part, sizeof(part), "%s%03X:2x2c", sep, s->from & 0xFFFu);
                break;
            case PCG_VIEW_GROUP_CUSTOM:
                m = snprintf(part, sizeof(part), "%s%03X:c%u,%u,%u,%u", sep, s->from & 0xFFFu, s->gw, s->gh, s->step_x, s->step_y);
                break;
            case PCG_VIEW_GROUP_NONE:
            default:
                m = snprintf(part, sizeof(part), "%s%03X:1x1", sep, s->from & 0xFFFu);
                break;
        }
        if (m < 0 || (size_t)m >= sizeof(part) || len + (size_t)m + 1u > size) return false;
        memcpy(buf + len, part, (size_t)m + 1u);
        len += (size_t)m;
    }
    return true;
}


/**
 * @brief Přečte desítkové číslo 1 až 4 číslic.
 * @param[in,out] p Ukazatel do textu; při úspěchu se posune za číslo.
 * @param[out] v Hodnota.
 * @return true = číslo přečteno.
 */
static bool pv_parse_dec(const char **p, unsigned *v)
{
    unsigned n = 0, digits = 0;
    while (**p >= '0' && **p <= '9') {
        if (++digits > 4) return false;
        n = n * 10u + (unsigned)(**p - '0');
        (*p)++;
    }
    if (digits == 0) return false;
    *v = n;
    return true;
}


/**
 * @brief Přečte hex číslo 1 až 3 číslic (malá i velká písmena).
 * @param[in,out] p Ukazatel do textu; při úspěchu se posune za číslo.
 * @param[out] v Hodnota.
 * @return true = číslo přečteno.
 */
static bool pv_parse_hex3(const char **p, unsigned *v)
{
    unsigned n = 0, digits = 0;
    for (;;) {
        const char ch = **p;
        unsigned d;
        if (ch >= '0' && ch <= '9') d = (unsigned)(ch - '0');
        else if (ch >= 'A' && ch <= 'F') d = (unsigned)(ch - 'A') + 10u;
        else if (ch >= 'a' && ch <= 'f') d = (unsigned)(ch - 'a') + 10u;
        else break;
        if (++digits > 3) return false;
        n = n * 16u + d;
        (*p)++;
    }
    if (digits == 0) return false;
    *v = n;
    return true;
}


/**
 * @brief Je text na @p p přesně předpona @p tok? Při shodě posune @p p za ni.
 * @param[in,out] p   Ukazatel do textu.
 * @param tok Hledaný token.
 * @return true = shoda.
 */
static bool pv_parse_token(const char **p, const char *tok)
{
    const size_t n = strlen(tok);
    if (strncmp(*p, tok, n) != 0) return false;
    *p += n;
    return true;
}


bool mz1500_pcg_view_layout_from_text(st_PCG_VIEW_LAYOUT *l, const char *text)
{
    if (!text || !*text) return false;
    st_PCG_VIEW_LAYOUT t;
    memset(&t, 0, sizeof(t));
    const char *p = text;
    for (;;) {
        if (t.nsections >= PCG_VIEW_MAX_SECTIONS) return false;
        st_PCG_VIEW_SECTION *s = &t.sec[t.nsections];
        if (!pv_parse_hex3(&p, &s->from)) return false;
        if (*p++ != ':') return false;
        if (pv_parse_token(&p, "1x1")) {
            s->group = PCG_VIEW_GROUP_NONE;
        } else if (pv_parse_token(&p, "2x2r")) {
            s->group = PCG_VIEW_GROUP_2X2_ROWS;
        } else if (pv_parse_token(&p, "2x2c")) {
            s->group = PCG_VIEW_GROUP_2X2_COLS;
        } else if (*p == 'c') {
            p++;
            s->group = PCG_VIEW_GROUP_CUSTOM;
            if (!pv_parse_dec(&p, &s->gw) || *p++ != ',') return false;
            if (!pv_parse_dec(&p, &s->gh) || *p++ != ',') return false;
            if (!pv_parse_dec(&p, &s->step_x) || *p++ != ',') return false;
            if (!pv_parse_dec(&p, &s->step_y)) return false;
        } else {
            return false;
        }
        if (s->group != PCG_VIEW_GROUP_CUSTOM) mz1500_pcg_view_section_rule(s, &s->gw, &s->gh, &s->step_x, &s->step_y);
        t.nsections++;
        if (*p == 0) break;
        if (*p++ != ';') return false;
    }
    /* statické podmínky bez šířky archu (blok nejvýš 64 < nejširší arch 128) */
    if (!pv_sections_valid(&t, PCG_VIEW_WIDTH_MAX)) return false;
    l->nsections = t.nsections;
    memcpy(l->sec, t.sec, sizeof(l->sec));
    return true;
}


/** @brief Šířka obrazovky v buňkách (návrh pravidla). */
#define PV_SCR_W 40u
/** @brief Výška obrazovky v buňkách (návrh pravidla). */
#define PV_SCR_H 25u

/**
 * @brief Jedna řada sousedů na obrazovce pro návrh pravidla: řádky (vodorovně) nebo sloupce (svisle).
 *
 * Buňka na pozici `pos` řady `line` má index `line * line_stride + pos * pos_stride`.
 */
typedef struct st_PV_SCAN_DIR {
    unsigned lines;       /**< počet řad (25 řádků, nebo 40 sloupců) */
    unsigned len;         /**< počet buněk v řadě */
    unsigned line_stride; /**< posun indexu buňky mezi řadami */
    unsigned pos_stride;  /**< posun indexu buňky mezi sousedy v řadě */
} st_PV_SCAN_DIR;

/** @brief Vodorovný směr: řádky obrazovky, soused vpravo. */
static const st_PV_SCAN_DIR c_PV_DIR_X = {PV_SCR_H, PV_SCR_W, PV_SCR_W, 1u};
/** @brief Svislý směr: sloupce obrazovky, soused dole. */
static const st_PV_SCAN_DIR c_PV_DIR_Y = {PV_SCR_W, PV_SCR_H, 1u, PV_SCR_W};

/**
 * @brief Nejčastější kladný rozdíl kódů sousedních buněk ve směru (při shodě menší).
 * @param code Kód každé z 1000 buněk, -1 = buňka se nepočítá.
 * @param dir  Směr.
 * @param[out] pairs Počet započítaných dvojic (d > 0).
 * @param[out] count Počet dvojic s vítězným rozdílem (0, když není žádná dvojice).
 * @return Vítězný rozdíl, 1 bez dvojice.
 */
static unsigned pv_suggest_step(const int code[MZ1500_PCG_SCREEN_CELLS], const st_PV_SCAN_DIR *dir, unsigned *pairs, unsigned *count)
{
    uint16_t hist[MZ1500_PCG_CHARS];
    memset(hist, 0, sizeof(hist));
    unsigned n = 0;
    for (unsigned l = 0; l < dir->lines; l++) {
        for (unsigned p = 0; p + 1u < dir->len; p++) {
            const unsigned i = l * dir->line_stride + p * dir->pos_stride;
            const int a = code[i], b = code[i + dir->pos_stride];
            if (a < 0 || b <= a) continue; /* nepočítaná buňka, opakovaná dlaždice nebo hranice objektu */
            hist[b - a]++;
            n++;
        }
    }
    unsigned best = 1, best_n = 0;
    for (unsigned d = 1; d < MZ1500_PCG_CHARS; d++) {
        if (hist[d] > best_n) { /* ostře větší: při shodě zůstane menší d */
            best = d;
            best_n = hist[d];
        }
    }
    *pairs = n;
    *count = best_n;
    return best;
}

/**
 * @brief Projde běhy buněk ve směru s krokem @p step; běh smí přeskočit jednu buňku.
 *
 * Běh začíná buňkou s kódem k, před kterou není ani soused s kódem k - step, ani buňka o dvě zpět
 * s kódem k - 2 * step. Pokračuje sousedem s kódem k + step (délka + 1), jinak buňkou o dvě dál
 * s kódem k + 2 * step (délka + 2, přeskočená buňka se do délky počítá); jinak končí. Počítají se
 * běhy délky aspoň 2.
 *
 * @param code Kód každé z 1000 buněk, -1 = buňka se nepočítá.
 * @param dir  Směr.
 * @param step Krok směru (1 až 1023).
 * @param[out] hist    Smí být NULL; jinak četnosti délek běhů, 41 položek (index = délka 0 až 40).
 * @param min_len      Nejmenší délka běhu, jehož buňky rozšíří rozsah (platí s @p cmin a @p cmax).
 * @param[in,out] cmin Smí být NULL (pak se rozsah nepočítá); nejmenší kód buněk navštívených v bězích
 *                     délky aspoň @p min_len (přeskočená buňka se nenavštíví).
 * @param[in,out] cmax Největší kód týchž buněk; NULL právě když @p cmin je NULL.
 */
static void pv_suggest_runs(const int code[MZ1500_PCG_SCREEN_CELLS], const st_PV_SCAN_DIR *dir, unsigned step, unsigned hist[PV_SCR_W + 1u],
                            unsigned min_len, unsigned *cmin, unsigned *cmax)
{
    const int st = (int)step;
    for (unsigned l = 0; l < dir->lines; l++) {
        int a[PV_SCR_W]; /* kódy řady, -1 = buňka se nepočítá */
        const int n = (int)dir->len;
        for (int p = 0; p < n; p++) a[p] = code[l * dir->line_stride + (unsigned)p * dir->pos_stride];
        for (int p = 0; p < n; p++) {
            const int k = a[p];
            if (k < 0) continue;
            /* není začátek běhu: předchůdce s krokem, nebo buňka o dvě zpět s dvojnásobným krokem */
            if (p >= 1 && a[p - 1] >= 0 && k - a[p - 1] == st) continue;
            if (p >= 2 && a[p - 2] >= 0 && k - a[p - 2] == 2 * st) continue;
            unsigned len = 1;
            int q = p, ck = k;
            for (;;) {
                if (q + 1 < n && a[q + 1] == ck + st) {
                    q += 1, ck += st, len += 1u;
                } else if (q + 2 < n && a[q + 2] == ck + 2 * st) {
                    q += 2, ck += 2 * st, len += 2u; /* přeskočená buňka (např. nápis přes bitmapu) se počítá */
                } else {
                    break;
                }
            }
            if (len < 2u) continue;
            if (hist) hist[len]++;
            if (cmin && len >= min_len) {
                /* kódy v běhu rostou: první buňka má nejmenší kód, poslední navštívená největší */
                if ((unsigned)k < *cmin) *cmin = (unsigned)k;
                if ((unsigned)ck > *cmax) *cmax = (unsigned)ck;
            }
        }
    }
}


/**
 * @brief Nejčastější délka běhu buněk ve směru s krokem @p step (při shodě menší); běhy podle pv_suggest_runs().
 * @param code Kód každé z 1000 buněk, -1 = buňka se nepočítá.
 * @param dir  Směr.
 * @param step Krok směru (1 až 1023).
 * @param max  Mez rozměru bloku ve směru.
 * @return Délka 2 až @p max, 1 bez běhu.
 */
static unsigned pv_suggest_size(const int code[MZ1500_PCG_SCREEN_CELLS], const st_PV_SCAN_DIR *dir, unsigned step, unsigned max)
{
    unsigned hist[PV_SCR_W + 1u]; /* délka běhu je nejvýš délka řady (40) */
    memset(hist, 0, sizeof(hist));
    pv_suggest_runs(code, dir, step, hist, 0u, NULL, NULL);
    unsigned best = 1, best_n = 0;
    for (unsigned len = 2; len <= PV_SCR_W; len++) {
        if (hist[len] > best_n) {
            best = len;
            best_n = hist[len];
        }
    }
    return best < max ? best : max;
}


bool mz1500_pcg_view_suggest_rule(const uint8_t vram_code[1024], const uint8_t vram_hi[1024], unsigned from, unsigned to,
                                  st_PCG_VIEW_SUGGEST *out)
{
    memset(out, 0, sizeof(*out));
    if (to > MZ1500_PCG_CHARS) to = MZ1500_PCG_CHARS;
    if (from >= to) return false;

    /* kód každé buňky obrazovky, -1 = buňka se nepočítá (PCG vypnuté, kód mimo úsek, nebo kód
     * na obrazovce víckrát - opakovaná dlaždice pozadí) */
    int code[MZ1500_PCG_SCREEN_CELLS];
    uint16_t seen[MZ1500_PCG_CHARS];
    memset(seen, 0, sizeof(seen));
    for (unsigned i = 0; i < MZ1500_PCG_SCREEN_CELLS; i++) {
        const unsigned k = ((unsigned)(vram_hi[i] & 0xC0u) << 2) | vram_code[i];
        code[i] = ((vram_hi[i] & 0x08u) && k >= from && k < to) ? (int)k : -1;
        if (code[i] >= 0) seen[k]++;
    }
    for (unsigned i = 0; i < MZ1500_PCG_SCREEN_CELLS; i++) {
        if (code[i] >= 0 && seen[code[i]] != 1u) code[i] = -1;
    }

    unsigned nx, ny;
    const unsigned sx = pv_suggest_step(code, &c_PV_DIR_X, &nx, &out->samples_x);
    const unsigned sy = pv_suggest_step(code, &c_PV_DIR_Y, &ny, &out->samples_y);
    if (nx + ny < 4u) { /* zahrnuje i případ bez dvojice v obou směrech */
        memset(out, 0, sizeof(*out));
        return false;
    }
    out->step_x = sx;
    out->step_y = sy;
    out->gw = nx ? pv_suggest_size(code, &c_PV_DIR_X, sx, PCG_VIEW_BLOCK_W_MAX) : 1u;
    out->gh = ny ? pv_suggest_size(code, &c_PV_DIR_Y, sy, PCG_VIEW_BLOCK_H_MAX) : 1u;
    /* rozsah struktury: buňky běhů délky aspoň gw (gh); aspoň jeden směr má dvojice, tedy běh délky
     * rovné nejčastější délce, takže rozsah je vždy neprázdný */
    unsigned cmin = MZ1500_PCG_CHARS, cmax = 0;
    if (out->gw >= 2u) pv_suggest_runs(code, &c_PV_DIR_X, sx, NULL, out->gw, &cmin, &cmax);
    if (out->gh >= 2u) pv_suggest_runs(code, &c_PV_DIR_Y, sy, NULL, out->gh, &cmin, &cmax);
    out->code_min = cmin;
    out->code_max = cmax;
    return true;
}


/**
 * @brief Vloží úsek na index @p k (následující úseky se posunou).
 * @param l Rozvržení.
 * @param k Index nového úseku (1 až nsections).
 * @param s Nový úsek.
 * @pre `l->nsections < PCG_VIEW_MAX_SECTIONS`; `s->from` leží mezi začátky sousedních úseků.
 */
static void pv_section_insert(st_PCG_VIEW_LAYOUT *l, unsigned k, const st_PCG_VIEW_SECTION *s)
{
    for (unsigned j = l->nsections; j > k; j--) l->sec[j] = l->sec[j - 1u];
    l->sec[k] = *s;
    l->nsections++;
}


bool mz1500_pcg_view_layout_split_at(st_PCG_VIEW_LAYOUT *l, unsigned code)
{
    if (code > MZ1500_PCG_CHARS) return false;
    if (code == 0u || code == MZ1500_PCG_CHARS) return true;
    const unsigned i = mz1500_pcg_view_layout_section_of(l, code);
    if (l->sec[i].from == code) return true;
    if (l->nsections >= PCG_VIEW_MAX_SECTIONS) return false;
    st_PCG_VIEW_SECTION ns = l->sec[i];
    ns.from = code;
    pv_section_insert(l, i + 1u, &ns);
    return true;
}


unsigned mz1500_pcg_view_layout_apply_suggest(st_PCG_VIEW_LAYOUT *l, unsigned i, const st_PCG_VIEW_SUGGEST *sg,
                                              bool *no_room)
{
    if (no_room) *no_room = false;
    if (i >= l->nsections || l->nsections > PCG_VIEW_MAX_SECTIONS) return i;
    const unsigned from = l->sec[i].from;
    const unsigned to = (i + 1u < l->nsections) ? l->sec[i + 1u].from : (unsigned)MZ1500_PCG_CHARS;

    /* struktura se omezí na úsek: návrh spočítaný nad jiným rozsahem kódů (třeba přes hranici
     * úseku) nesmí vložit úsek mimo úsek i a rozbít vzestupné pořadí úseků; struktura úplně mimo
     * úsek nerozdělí nic a pravidlo platí pro celý úsek */
    const unsigned cmin = (sg->code_min > from) ? sg->code_min : from;
    const unsigned cmax = (sg->code_max < to - 1u) ? sg->code_max : to - 1u;
    const bool inside = cmin <= cmax;

    /* vyčlenění struktury do vlastního úseku (jen když se nové úseky vejdou všechny) */
    const bool split_before = inside && cmin > from;
    const bool split_after = inside && cmax + 1u < to;
    const unsigned need = (split_before ? 1u : 0u) + (split_after ? 1u : 0u);
    const bool full = need > 0u && l->nsections + need > PCG_VIEW_MAX_SECTIONS;
    if (!full) {
        const st_PCG_VIEW_SECTION orig = l->sec[i];
        if (split_before) {
            st_PCG_VIEW_SECTION ns = orig;
            ns.from = cmin;
            pv_section_insert(l, i + 1u, &ns);
            i++;
        }
        if (split_after) {
            st_PCG_VIEW_SECTION ns = orig;
            ns.from = cmax + 1u;
            pv_section_insert(l, i + 1u, &ns);
        }
    }
    if (no_room) *no_room = full;
    st_PCG_VIEW_SECTION *s = &l->sec[i];

    /* předvolba, když se s ní návrh shoduje ve všech čtyřech hodnotách, jinak CUSTOM */
    static const en_PCG_VIEW_GROUP k_presets[3] = {PCG_VIEW_GROUP_NONE, PCG_VIEW_GROUP_2X2_ROWS, PCG_VIEW_GROUP_2X2_COLS};
    s->group = PCG_VIEW_GROUP_CUSTOM;
    for (unsigned k = 0; k < 3u; k++) {
        st_PCG_VIEW_SECTION p = *s;
        p.group = k_presets[k];
        unsigned gw, gh, sx, sy;
        mz1500_pcg_view_section_rule(&p, &gw, &gh, &sx, &sy);
        if (gw == sg->gw && gh == sg->gh && sx == sg->step_x && sy == sg->step_y) {
            s->group = k_presets[k];
            break;
        }
    }
    if (s->group == PCG_VIEW_GROUP_CUSTOM) {
        s->gw = sg->gw, s->gh = sg->gh, s->step_x = sg->step_x, s->step_y = sg->step_y;
    } else {
        mz1500_pcg_view_section_rule(s, &s->gw, &s->gh, &s->step_x, &s->step_y);
    }
    return i;
}


unsigned mz1500_pcg_view_width_for_block(unsigned width, unsigned gw)
{
    if (gw <= width) return width;
    static const unsigned k_widths[3] = {16, 32, 40};
    for (unsigned k = 0; k < 3u; k++) {
        if (k_widths[k] >= gw) return k_widths[k];
    }
    return gw;
}


unsigned mz1500_pcg_view_layout_rows(const st_PCG_VIEW_ARRANGE *a)
{
    return a ? a->rows : 0u;
}


int mz1500_pcg_view_layout_code_at(const st_PCG_VIEW_ARRANGE *a, unsigned col, unsigned row)
{
    if (!a || col >= a->width || row >= a->rows) return -1;
    return a->code_at[row * a->width + col];
}


bool mz1500_pcg_view_layout_pos_of(const st_PCG_VIEW_ARRANGE *a, unsigned code, unsigned *col, unsigned *row)
{
    if (!a || code >= MZ1500_PCG_CHARS || a->rows == 0 || a->width == 0) return false;
    const unsigned pos = a->pos_of[code];
    *col = pos % a->width;
    *row = pos / a->width;
    return true;
}


void mz1500_pcg_view_render_sheet(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE],
                                  const st_PCG_VIEW_ARRANGE *a, en_PCG_VIEW_PLANES planes,
                                  const uint8_t colors[8][4], uint8_t *dst, size_t stride)
{
    const unsigned rows = mz1500_pcg_view_layout_rows(a);
    if (rows == 0) return;

    for (unsigned r = 0; r < rows; r++) {
        for (unsigned c = 0; c < a->width; c++) {
            uint8_t *cell = dst + (size_t)r * 8u * stride + (size_t)c * 8u * 4u;
            const int code = mz1500_pcg_view_layout_code_at(a, c, r);
            if (code < 0) {
                /* prázdné místo: barva 0, alfa 0 */
                for (unsigned y = 0; y < 8; y++) {
                    memset(cell + (size_t)y * stride, 0, 8u * 4u);
                }
            } else {
                mz1500_pcg_view_render_char(plane, (unsigned)code, planes, colors, cell, stride);
            }
        }
    }
}


void mz1500_pcg_view_export_size(unsigned cols, unsigned rows, unsigned scale, bool grid, unsigned *w, unsigned *h)
{
    *w = cols * 8u * scale + ((grid && cols > 0) ? cols - 1u : 0u);
    *h = rows * 8u * scale + ((grid && rows > 0) ? rows - 1u : 0u);
}


bool mz1500_pcg_view_export_compose(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const st_PCG_VIEW_ARRANGE *a,
                                    unsigned col0, unsigned row0, unsigned cols, unsigned rows,
                                    en_PCG_VIEW_PLANES planes, const uint8_t colors[8][4],
                                    unsigned scale, bool grid, bool transparent, uint8_t *dst)
{
    const unsigned sheet_rows = mz1500_pcg_view_layout_rows(a);
    if (sheet_rows == 0 || cols == 0 || rows == 0) return false;
    if (scale < 1 || scale > PCG_VIEW_EXPORT_SCALE_MAX) return false;
    if (col0 + cols > a->width || row0 + rows > sheet_rows) return false;

    unsigned w, h;
    mz1500_pcg_view_export_size(cols, rows, scale, grid, &w, &h);
    const size_t stride = (size_t)w * 4u;
    const unsigned step = 8u * scale + (grid ? 1u : 0u); /* vzdálenost začátků sousedních znaků */
    const uint8_t bg[4] = {0, 0, 0, (uint8_t)(transparent ? 0 : 0xFF)};
    const uint8_t gc[4] = {(uint8_t)((PCG_VIEW_EXPORT_GRID_RGB >> 16) & 0xFFu), (uint8_t)((PCG_VIEW_EXPORT_GRID_RGB >> 8) & 0xFFu),
                           (uint8_t)(PCG_VIEW_EXPORT_GRID_RGB & 0xFFu), 0xFF};

    /* podklad celé plochy barvou mřížky (zůstane jen v mezerách mezi znaky) */
    for (unsigned y = 0; y < h; y++) {
        uint8_t *row = dst + (size_t)y * stride;
        for (unsigned x = 0; x < w; x++) memcpy(row + (size_t)x * 4u, gc, 4);
    }

    uint8_t ch[8 * 8 * 4];
    for (unsigned r = 0; r < rows; r++) {
        for (unsigned c = 0; c < cols; c++) {
            const int code = mz1500_pcg_view_layout_code_at(a, col0 + c, row0 + r);
            if (code >= 0) {
                mz1500_pcg_view_render_char(plane, (unsigned)code, planes, colors, ch, 8u * 4u);
            } else {
                memset(ch, 0, sizeof(ch));
            }
            for (unsigned py = 0; py < 8u * scale; py++) {
                uint8_t *out = dst + (size_t)(r * step + py) * stride + (size_t)(c * step) * 4u;
                const uint8_t *src_row = &ch[(py / scale) * 8u * 4u];
                for (unsigned px = 0; px < 8u * scale; px++) {
                    const uint8_t *s = &src_row[(px / scale) * 4u];
                    memcpy(out + (size_t)px * 4u, (s[3] == 0) ? bg : s, 4);
                }
            }
        }
    }
    return true;
}


void mz1500_pcg_view_scan(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE],
                          const uint8_t prev[3][MZ1500_PCG_PLANE_SIZE],
                          const uint8_t vram_code[1024], const uint8_t vram_hi[1024],
                          uint8_t flags[MZ1500_PCG_CHARS], uint16_t use_count[MZ1500_PCG_CHARS])
{
    memset(use_count, 0, sizeof(uint16_t) * MZ1500_PCG_CHARS);

    for (unsigned code = 0; code < MZ1500_PCG_CHARS; code++) {
        const size_t base = (size_t)code * 8u;
        uint8_t f = 0;
        for (unsigned p = 0; p < 3 && !(f & PCG_VIEW_F_DEFINED); p++) {
            for (unsigned y = 0; y < 8; y++) {
                if (plane[p][base + y]) {
                    f |= PCG_VIEW_F_DEFINED;
                    break;
                }
            }
        }
        if (prev) {
            for (unsigned p = 0; p < 3; p++) {
                if (memcmp(&plane[p][base], &prev[p][base], 8) != 0) {
                    f |= PCG_VIEW_F_CHANGED;
                    break;
                }
            }
        }
        flags[code] = f;
    }

    /* obrazovka: jen prvních 1000 buněk (40 x 25), jako vykreslovač */
    for (unsigned i = 0; i < MZ1500_PCG_SCREEN_CELLS; i++) {
        if (!(vram_hi[i] & 0x08u)) continue;
        const unsigned code = ((unsigned)(vram_hi[i] & 0xC0u) << 2) | vram_code[i];
        if (use_count[code] < 0xFFFFu) use_count[code]++;
        flags[code] |= PCG_VIEW_F_USED;
    }
}
