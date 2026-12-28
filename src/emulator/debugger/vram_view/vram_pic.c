/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file vram_pic.c
 * @brief Obrázek pro VRAM MZ-800 mimo stroj (viz vram_pic.h).
 */

#include <string.h>

#include <glib.h>
#include <json-glib/json-glib.h>

#include "vram_pic.h"

/** @brief Jména rovin v souboru. */
static const char *const k_planes[4] = {"I", "II", "III", "IV"};

unsigned vram_pic_mode_planes(int dmd)
{
    if (dmd & 0x08) return 0x03u;
    if (dmd & 0x02) return 0x0Fu;
    return (dmd & 0x01) ? 0x0Cu : 0x03u;
}

/* ================================================================
 * Soubor JSON
 * ================================================================ */

char *vram_pic_to_json(const st_VRAM_PIC *p)
{
    JsonBuilder *b = json_builder_new();
    json_builder_begin_object(b);
    json_builder_set_member_name(b, "format");
    json_builder_add_string_value(b, VRAM_PIC_FORMAT);
    json_builder_set_member_name(b, "version");
    json_builder_add_int_value(b, VRAM_PIC_VERSION);
    json_builder_set_member_name(b, "machine");
    json_builder_add_string_value(b, VRAM_PIC_MACHINE);
    json_builder_set_member_name(b, "dmd");
    json_builder_add_int_value(b, p->dmd);
    json_builder_set_member_name(b, "palette");
    json_builder_begin_array(b);
    for (int i = 0; i < 4; i++) json_builder_add_int_value(b, p->palette.plt[i]);
    json_builder_end_array(b);
    json_builder_set_member_name(b, "palgrp");
    json_builder_add_int_value(b, p->palette.palgrp);
    json_builder_set_member_name(b, "border");
    json_builder_add_int_value(b, p->border);
    json_builder_set_member_name(b, "planes");
    json_builder_begin_object(b);
    for (int i = 0; i < 4; i++) {
        if (!(p->plane_mask >> i & 1u)) continue;
        gchar *t = g_base64_encode(p->plane[i], VRAM_SIM_PLANE_SIZE);
        json_builder_set_member_name(b, k_planes[i]);
        json_builder_add_string_value(b, t);
        g_free(t);
    }
    json_builder_end_object(b);
    json_builder_end_object(b);

    JsonNode *root = json_builder_get_root(b);
    JsonGenerator *g = json_generator_new();
    json_generator_set_pretty(g, TRUE);
    json_generator_set_indent(g, 2);
    json_generator_set_root(g, root);
    gchar *text = json_generator_to_data(g, NULL);
    g_object_unref(g);
    json_node_free(root);
    g_object_unref(b);
    return text;
}

/** @brief Celé číslo z uzlu v mezích 0..max; false = jiný typ nebo mimo meze. */
static bool pic_node_int(JsonNode *n, gint64 max, uint8_t *out)
{
    if (!n || !JSON_NODE_HOLDS_VALUE(n) || json_node_get_value_type(n) != G_TYPE_INT64) return false;
    const gint64 v = json_node_get_int(n);
    if (v < 0 || v > max) return false;
    *out = (uint8_t)v;
    return true;
}

/** @brief Text členu, NULL = chybí nebo není text. */
static const char *pic_member_str(JsonObject *o, const char *name)
{
    JsonNode *n = json_object_get_member(o, name);
    return n && JSON_NODE_HOLDS_VALUE(n) && json_node_get_value_type(n) == G_TYPE_STRING ? json_node_get_string(n) : NULL;
}

/** @brief Rovina z base64; přijme jen zápis, který by modul sám vytvořil (přesná délka, bez mezer). */
static bool pic_read_plane(const char *t, uint8_t *dst)
{
    if (!t) return false;
    gsize n = 0;
    guchar *d = g_base64_decode(t, &n);
    bool ok = n == VRAM_SIM_PLANE_SIZE;
    if (ok) {
        gchar *back = g_base64_encode(d, n);
        ok = strcmp(back, t) == 0;
        g_free(back);
    }
    if (ok) memcpy(dst, d, n);
    g_free(d);
    return ok;
}

/** @brief Přečte kořenový objekt do @p w (vynulovaný). */
static en_VRAM_PIC_ERR pic_read(JsonObject *root, st_VRAM_PIC *w)
{
    const char *fmt = pic_member_str(root, "format");
    if (!fmt || strcmp(fmt, VRAM_PIC_FORMAT) != 0) return VRAM_PIC_ERR_FORMAT;
    JsonNode *ver = json_object_get_member(root, "version");
    if (!ver || !JSON_NODE_HOLDS_VALUE(ver) || json_node_get_value_type(ver) != G_TYPE_INT64 || json_node_get_int(ver) < 1)
        return VRAM_PIC_ERR_FORMAT;
    if (json_node_get_int(ver) > VRAM_PIC_VERSION) return VRAM_PIC_ERR_VERSION;
    const char *machine = pic_member_str(root, "machine");
    if (!machine || strcmp(machine, VRAM_PIC_MACHINE) != 0) return VRAM_PIC_ERR_FORMAT;

    if (!pic_node_int(json_object_get_member(root, "dmd"), 15, &w->dmd)
        || !pic_node_int(json_object_get_member(root, "palgrp"), 3, &w->palette.palgrp)
        || !pic_node_int(json_object_get_member(root, "border"), 15, &w->border))
        return VRAM_PIC_ERR_DATA;
    JsonNode *pal = json_object_get_member(root, "palette");
    if (!pal || !JSON_NODE_HOLDS_ARRAY(pal) || json_array_get_length(json_node_get_array(pal)) != 4) return VRAM_PIC_ERR_DATA;
    for (guint i = 0; i < 4; i++)
        if (!pic_node_int(json_array_get_element(json_node_get_array(pal), i), 15, &w->palette.plt[i])) return VRAM_PIC_ERR_DATA;

    JsonNode *pn = json_object_get_member(root, "planes");
    if (!pn || !JSON_NODE_HOLDS_OBJECT(pn)) return VRAM_PIC_ERR_DATA;
    JsonObject *planes = json_node_get_object(pn);
    for (int i = 0; i < 4; i++) {
        if (!json_object_has_member(planes, k_planes[i])) continue;
        if (!pic_read_plane(pic_member_str(planes, k_planes[i]), w->plane[i])) return VRAM_PIC_ERR_DATA;
        w->plane_mask |= (uint8_t)(1u << i);
    }
    if (w->plane_mask != 0x03 && w->plane_mask != 0x0C && w->plane_mask != 0x0F) return VRAM_PIC_ERR_DATA;
    if ((vram_pic_mode_planes(w->dmd) & ~(unsigned)w->plane_mask) != 0) return VRAM_PIC_ERR_DATA;
    return VRAM_PIC_OK;
}

en_VRAM_PIC_ERR vram_pic_from_json(const char *text, size_t len, st_VRAM_PIC *out)
{
    if (!text || len == 0 || len > VRAM_PIC_FILE_MAX) return VRAM_PIC_ERR_FORMAT;
    JsonParser *parser = json_parser_new();
    en_VRAM_PIC_ERR err = VRAM_PIC_ERR_FORMAT;
    if (json_parser_load_from_data(parser, text, (gssize)len, NULL)) {
        JsonNode *root = json_parser_get_root(parser);
        if (root && JSON_NODE_HOLDS_OBJECT(root)) {
            st_VRAM_PIC *w = g_new0(st_VRAM_PIC, 1);
            err = pic_read(json_node_get_object(root), w);
            if (err == VRAM_PIC_OK) *out = *w;
            g_free(w);
        }
    }
    g_object_unref(parser);
    return err;
}

/* ================================================================
 * Převod z bodů RGBA
 * ================================================================ */

/** @brief Vážená druhá mocnina vzdálenosti barev (váhy podle citlivosti oka na R, G, B). */
static inline uint32_t pic_dist(int r, int g, int b, uint32_t c)
{
    const int dr = r - (int)(c >> 16 & 0xFF), dg = g - (int)(c >> 8 & 0xFF), db = b - (int)(c & 0xFF);
    return (uint32_t)(3 * dr * dr + 6 * dg * dg + db * db);
}

/**
 * @brief Přepočte zdroj na plochu @p cw x 200 bodů 0xRRGGBB.
 *
 * Bod plochy je průměr zdrojových bodů, které pokrývá (aspoň jednoho).
 */
static void pic_resample(const uint8_t *rgba, int w, int h, int cw, uint32_t *dst)
{
    /* plocha obrázku v bodech cíle */
    int dw = cw, dh = VRAM_SIM_CANVAS_H;
    if (!((w == 320 || w == 640) && (h == 200 || h == 400))) {
        /* celá plocha je 640 x 400 čtvercových bodů, tedy 8 : 5 */
        if ((int64_t)w * 5 >= (int64_t)h * 8) dh = (int)(((int64_t)h * 640 + w) / (2 * (int64_t)w));
        else dw = (int)(((int64_t)w * 400 * cw / 640 * 2 + h) / (2 * (int64_t)h));
        if (dw < 1) dw = 1;
        if (dh < 1) dh = 1;
        if (dw > cw) dw = cw;
        if (dh > VRAM_SIM_CANVAS_H) dh = VRAM_SIM_CANVAS_H;
    }
    const int ox = (cw - dw) / 2, oy = (VRAM_SIM_CANVAS_H - dh) / 2;
    memset(dst, 0, (size_t)cw * VRAM_SIM_CANVAS_H * sizeof(*dst));
    for (int y = 0; y < dh; y++) {
        const int sy0 = (int)((int64_t)y * h / dh);
        int sy1 = (int)((int64_t)(y + 1) * h / dh);
        if (sy1 <= sy0) sy1 = sy0 + 1;
        for (int x = 0; x < dw; x++) {
            const int sx0 = (int)((int64_t)x * w / dw);
            int sx1 = (int)((int64_t)(x + 1) * w / dw);
            if (sx1 <= sx0) sx1 = sx0 + 1;
            uint64_t r = 0, g = 0, b = 0;
            for (int sy = sy0; sy < sy1; sy++) {
                const uint8_t *s = rgba + ((size_t)sy * (size_t)w + (size_t)sx0) * 4u;
                for (int sx = sx0; sx < sx1; sx++, s += 4) {
                    r += (uint32_t)s[0] * s[3];
                    g += (uint32_t)s[1] * s[3];
                    b += (uint32_t)s[2] * s[3];
                }
            }
            const uint64_t n = (uint64_t)(sx1 - sx0) * (uint64_t)(sy1 - sy0) * 255u;
            dst[(oy + y) * cw + ox + x] = (uint32_t)((r + n / 2) / n) << 16 | (uint32_t)((g + n / 2) / n) << 8 | (uint32_t)((b + n / 2) / n);
        }
    }
}

/**
 * @brief Vybere 2 nebo 4 barvy s nejmenší součtovou odchylkou; výsledek vzestupně podle IGRB.
 *
 * Body se napřed sečtou do 4096 skupin podle horních 4 bitů složek, aby se 1820 čtveřic
 * nepočítalo nad každým bodem.
 */
static void pic_best_colors(const uint32_t *src, size_t count, const uint32_t rgb[16], int n, uint8_t *best)
{
    typedef struct { uint32_t n; uint64_t r, g, b; } st_BUCKET;
    st_BUCKET *bk = g_new0(st_BUCKET, 4096);
    for (size_t i = 0; i < count; i++) {
        const uint32_t c = src[i];
        st_BUCKET *k = &bk[(c >> 12 & 0xF00) | (c >> 8 & 0x0F0) | (c >> 4 & 0x00F)];
        k->n++;
        k->r += c >> 16 & 0xFF;
        k->g += c >> 8 & 0xFF;
        k->b += c & 0xFF;
    }
    uint64_t (*cost)[16] = g_malloc(4096 * sizeof(*cost));
    int used = 0;
    for (int i = 0; i < 4096; i++) {
        if (!bk[i].n) continue;
        const int r = (int)(bk[i].r / bk[i].n), g = (int)(bk[i].g / bk[i].n), b = (int)(bk[i].b / bk[i].n);
        for (int c = 0; c < 16; c++) cost[used][c] = (uint64_t)pic_dist(r, g, b, rgb[c]) * bk[i].n;
        used++;
    }
    uint64_t min = UINT64_MAX;
    for (unsigned set = 0; set < 0x10000u; set++) {
        uint8_t col[4];
        int k = 0;
        for (int c = 0; c < 16 && k <= n; c++) {
            if (!(set >> c & 1u)) continue;
            if (k < n) col[k] = (uint8_t)c;
            k++;
        }
        if (k != n) continue;
        uint64_t sum = 0;
        for (int i = 0; i < used && sum < min; i++) {
            uint64_t m = cost[i][col[0]];
            for (int j = 1; j < n; j++)
                if (cost[i][col[j]] < m) m = cost[i][col[j]];
            sum += m;
        }
        if (sum < min) {
            min = sum;
            memcpy(best, col, (size_t)n);
        }
    }
    g_free(cost);
    g_free(bk);
}

bool vram_pic_from_rgba(const uint8_t *rgba, int w, int h, const st_VRAM_PIC_CONVERT *c, st_VRAM_PIC *out, bool *exact)
{
    if (!rgba || w < 1 || h < 1 || w > VRAM_PIC_SRC_MAX || h > VRAM_PIC_SRC_MAX) return false;
    if (c->dmd < 0 || c->dmd > 6 || c->dmd == 3) return false;
    const int cw = (c->dmd & 0x04) ? 640 : 320;
    const size_t count = (size_t)cw * VRAM_SIM_CANVAS_H;
    uint32_t *src = g_new(uint32_t, count);
    pic_resample(rgba, w, h, cw, src);

    st_VRAM_SIM_PALETTE pal = c->palette;
    const int codes_n = 1 << vram_sim_bits_per_pixel(vram_sim_decode_mode((uint8_t)c->dmd));
    if (c->best_palette) {
        if (codes_n == 16) {
            for (int i = 0; i < 4; i++) pal.plt[i] = (uint8_t)i; /* skupina 0 = kódy 0 až 3 */
            pal.palgrp = 0;
        } else {
            pic_best_colors(src, count, c->rgb, codes_n, pal.plt);
        }
    }
    uint8_t igrb[VRAM_SIM_CODE_COUNT];
    vram_sim_code_colors((uint8_t)c->dmd, &pal, igrb);

    uint8_t *codes = g_new(uint8_t, count);
    bool same = true;
    uint32_t last = 0;
    int last_code = -1;
    for (size_t i = 0; i < count; i++) {
        if (last_code < 0 || src[i] != last) {
            uint32_t min = UINT32_MAX;
            last = src[i];
            for (int k = 0; k < codes_n; k++) {
                const uint32_t d = pic_dist((int)(last >> 16 & 0xFF), (int)(last >> 8 & 0xFF), (int)(last & 0xFF), c->rgb[igrb[k]]);
                if (d < min) {
                    min = d;
                    last_code = k;
                }
            }
            if (min != 0) same = false;
        }
        codes[i] = (uint8_t)last_code;
    }
    memset(out, 0, sizeof(*out));
    out->dmd = (uint8_t)c->dmd;
    out->plane_mask = (uint8_t)vram_pic_mode_planes(c->dmd);
    out->palette = pal;
    out->border = c->border & 0x0F;
    vram_pic_put_codes(out, codes);
    g_free(codes);
    g_free(src);
    if (exact) *exact = same;
    return true;
}

void vram_pic_put_codes(st_VRAM_PIC *p, const uint8_t *codes)
{
    st_VRAM_SIM_STATE s;
    memset(&s, 0, sizeof(s));
    s.dmd = p->dmd;
    s.has_exvram = 1;
    const int cw = (p->dmd & 0x04) ? 640 : 320;
    for (int y = 0; y < VRAM_SIM_CANVAS_H; y++) {
        for (int x = 0; x < cw; x++) {
            st_VRAM_PIXEL_LOC loc[VRAM_SIM_MAX_PIXEL_LOCATIONS];
            const int n = vram_sim_locate_pixel(&s, x, y, loc);
            const uint8_t code = codes[y * cw + x];
            for (int i = 0; i < n; i++) {
                uint8_t *b = &p->plane[loc[i].plane_index][loc[i].byte_offset];
                const uint8_t bit = (uint8_t)(1u << loc[i].bit_in_byte);
                *b = (code >> i & 1u) ? (uint8_t)(*b | bit) : (uint8_t)(*b & ~bit);
            }
        }
    }
}

/* ================================================================
 * Text ASM a hex
 * ================================================================ */

/** @brief Přidá bajt v zápisu ASM (vždy s úvodní nulou: 0FFh, 012h). */
static void pic_asm_byte(GString *s, bool first, uint8_t v)
{
    g_string_append_printf(s, "%s0%02Xh", first ? "" : ",", v);
}

char *vram_pic_export_text(const st_VRAM_PIC *p, en_VRAM_PIC_TEXT fmt, const char *label)
{
    if (p->dmd & 0x08) return NULL;
    if (!label || !label[0]) label = "picture";
    const bool wide = (p->dmd & 0x04) != 0;
    const unsigned mask = vram_pic_mode_planes(p->dmd);
    const int row = wide ? 80 : 40;
    GString *s = g_string_sized_new(160 * 1024);
    const char *rem = fmt == VRAM_PIC_TEXT_ASM ? "; " : "# ";
    g_string_append_printf(s, "%sMZ-800 picture %dx200, %d colors, DMD 0%Xh\n", rem, wide ? 640 : 320,
                           1 << vram_sim_bits_per_pixel(vram_sim_decode_mode(p->dmd)), p->dmd);
    if (fmt == VRAM_PIC_TEXT_ASM) {
        g_string_append_printf(s, "%s_dmd:\n        DB 0%02Xh  ; port 0CEh\n", label, p->dmd);
        g_string_append_printf(s, "%s_palette:\n        DB ", label);
        for (int i = 0; i < 4; i++) pic_asm_byte(s, i == 0, (uint8_t)(i << 4 | p->palette.plt[i]));
        pic_asm_byte(s, false, (uint8_t)(0x40 | p->palette.palgrp));
        g_string_append(s, "  ; port 0F0h\n");
        g_string_append_printf(s, "%s_border:\n        DB 0%02Xh  ; port 06CFh\n", label, p->border);
    } else {
        g_string_append_printf(s, "# palette %X %X %X %X, PALGRP %d, border %X\n", p->palette.plt[0], p->palette.plt[1], p->palette.plt[2],
                               p->palette.plt[3], p->palette.palgrp, p->border);
    }
    for (int pl = 0; pl < 4; pl += wide ? 2 : 1) {
        if (!(mask >> pl & 1u)) continue;
        if (wide) g_string_append_printf(s, "%splanes %s (even bytes) and %s (odd bytes)\n", rem, k_planes[pl], k_planes[pl + 1]);
        else g_string_append_printf(s, "%splane %s\n", rem, k_planes[pl]);
        if (fmt == VRAM_PIC_TEXT_ASM) g_string_append_printf(s, "%s_%s:\n", label, k_planes[pl]);
        const int total = row * VRAM_SIM_CANVAS_H;
        for (int i = 0; i < total; i++) {
            const uint8_t v = wide ? p->plane[pl + (i & 1)][i >> 1] : p->plane[pl][i];
            const int col = i % 20;
            if (fmt == VRAM_PIC_TEXT_ASM) {
                if (col == 0) g_string_append(s, "        DB ");
                pic_asm_byte(s, col == 0, v);
                if (col == 19) {
                    if (i % row == 19) g_string_append_printf(s, "  ; row %d", i / row);
                    g_string_append_c(s, '\n');
                }
            } else {
                if (col == 0) g_string_append_printf(s, "%04X:", i);
                g_string_append_printf(s, " %02X", v);
                if (col == 19) g_string_append_c(s, '\n');
            }
        }
    }
    return g_string_free(s, FALSE);
}
