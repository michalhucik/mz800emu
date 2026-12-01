/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file mz1500_pcg_project.c
 * @brief Soubor projektu okna PCG Editor (viz mz1500_pcg_project.h): JSON přes json-glib, data přes base64 GLib.
 *
 * Čtení ověřuje každý člen typem uzlu (celá čísla jen jako G_TYPE_INT64, texty jako
 * G_TYPE_STRING) a data base64: g_base64_decode() znaky mimo abecedu tiše přeskočí (ověřeno
 * testem pcg1500_project), proto modul text nejdřív přísně zkontroluje
 * (pcg_project_b64_strict(): abeceda RFC 4648, délka násobek 4, doplnění `=` jen na konci)
 * a po dekódování ověří přesnou délku dat.
 *
 * Soubor nesmí mít podmínky na `MZARCH` ani vkládat hlavičky jádra: testy se překládají
 * s `MZARCH=800` a modul si přikládají výčtem zdrojů.
 *
 * @par Vlákna
 * Bez stavu, reentrantní.
 */

#include <stdio.h>
#include <string.h>

#include <glib.h>
#include <json-glib/json-glib.h>

#include "mz1500_pcg_project.h"

/** @brief Jména rovin v členu `pcg` (pořadí rovin 1 až 3). */
static const char *const k_plane_names[3] = {"blue", "red", "green"};


/* ===== Zápis ===== */

/**
 * @brief Přidá člen s daty v base64.
 * @param b    Stavitel JSON (uvnitř objektu).
 * @param name Jméno členu.
 * @param data Data.
 * @param len  Délka dat.
 */
static void pcg_project_add_b64(JsonBuilder *b, const char *name, const uint8_t *data, size_t len)
{
    gchar *t = g_base64_encode(data, len);
    json_builder_set_member_name(b, name);
    json_builder_add_string_value(b, t);
    g_free(t);
}

char *mz1500_pcg_project_to_json(const st_PCG_PROJECT *p)
{
    JsonBuilder *b = json_builder_new();
    json_builder_begin_object(b);

    json_builder_set_member_name(b, "format");
    json_builder_add_string_value(b, PCG_PROJECT_FORMAT);
    json_builder_set_member_name(b, "version");
    json_builder_add_int_value(b, PCG_PROJECT_VERSION);
    json_builder_set_member_name(b, "machine");
    json_builder_add_string_value(b, PCG_PROJECT_MACHINE);

    json_builder_set_member_name(b, "pcg");
    json_builder_begin_object(b);
    for (unsigned i = 0; i < 3; i++) pcg_project_add_b64(b, k_plane_names[i], p->plane[i], MZ1500_PCG_PLANE_SIZE);
    json_builder_end_object(b);

    json_builder_set_member_name(b, "palette");
    json_builder_begin_array(b);
    for (unsigned i = 0; i < 8; i++) json_builder_add_int_value(b, p->palette[i]);
    json_builder_end_array(b);

    json_builder_set_member_name(b, "port_f0");
    json_builder_add_int_value(b, p->port_f0);

    if (p->has_screen) {
        json_builder_set_member_name(b, "screen");
        json_builder_begin_object(b);
        pcg_project_add_b64(b, "vram", p->vram, PCG_PROJECT_VRAM_SIZE);
        json_builder_end_object(b);
    }

    if (p->has_sheet) {
        json_builder_set_member_name(b, "sheet");
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "width");
        json_builder_add_int_value(b, p->sheet_width);
        json_builder_set_member_name(b, "sections");
        json_builder_add_string_value(b, p->sheet_sections);
        json_builder_end_object(b);
    }

    json_builder_set_member_name(b, "sprites");
    json_builder_begin_array(b);
    const unsigned n = p->nsprites <= PCG_SPRITES_MAX ? p->nsprites : PCG_SPRITES_MAX;
    for (unsigned i = 0; i < n; i++) {
        const st_PCG_SPRITE *s = &p->sprites[i];
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "name");
        json_builder_add_string_value(b, s->name);
        json_builder_set_member_name(b, "width");
        json_builder_add_int_value(b, s->w);
        json_builder_set_member_name(b, "height");
        json_builder_add_int_value(b, s->h);
        json_builder_set_member_name(b, "cells");
        json_builder_begin_array(b);
        for (unsigned y = 0; y < s->h && y < PCG_SPRITE_H_MAX; y++)
            for (unsigned x = 0; x < s->w && x < PCG_SPRITE_W_MAX; x++) json_builder_add_int_value(b, s->cell[y][x]);
        json_builder_end_array(b);
        json_builder_end_object(b);
    }
    json_builder_end_array(b);

    json_builder_end_object(b);

    JsonNode *root = json_builder_get_root(b);
    JsonGenerator *gen = json_generator_new();
    json_generator_set_root(gen, root);
    json_generator_set_pretty(gen, TRUE);
    json_generator_set_indent(gen, 2);
    gchar *out = json_generator_to_data(gen, NULL);
    g_object_unref(gen);
    json_node_unref(root);
    g_object_unref(b);
    return out;
}


/* ===== Čtení ===== */

/**
 * @brief Celé číslo členu objektu.
 * @param o    Objekt.
 * @param name Jméno členu.
 * @param[out] v Hodnota.
 * @return false = člen chybí nebo není celé číslo.
 */
static bool pcg_project_get_int(JsonObject *o, const char *name, gint64 *v)
{
    JsonNode *n = json_object_get_member(o, name);
    if (!n || !JSON_NODE_HOLDS_VALUE(n) || json_node_get_value_type(n) != G_TYPE_INT64) return false;
    *v = json_node_get_int(n);
    return true;
}

/**
 * @brief Text členu objektu.
 * @param o    Objekt.
 * @param name Jméno členu.
 * @return Text (patří parseru), NULL = člen chybí nebo není text.
 */
static const char *pcg_project_get_str(JsonObject *o, const char *name)
{
    JsonNode *n = json_object_get_member(o, name);
    if (!n || !JSON_NODE_HOLDS_VALUE(n) || json_node_get_value_type(n) != G_TYPE_STRING) return NULL;
    return json_node_get_string(n);
}

/**
 * @brief Objekt členu objektu.
 * @return Objekt (patří parseru), NULL = člen chybí nebo není objekt.
 */
static JsonObject *pcg_project_get_obj(JsonObject *o, const char *name)
{
    JsonNode *n = json_object_get_member(o, name);
    if (!n || !JSON_NODE_HOLDS_OBJECT(n)) return NULL;
    return json_node_get_object(n);
}

/**
 * @brief Je text přísně platné base64 (RFC 4648, oddíl 4) s doplněním?
 *
 * g_base64_decode() znaky mimo abecedu (mezery, konce řádků, `-`, `_`, `!`, ...) tiše
 * přeskočí a s chybějícím doplněním si poradí po svém; soubor projektu je proto před
 * dekódováním zkontrolovaný zvlášť.
 *
 * @param t Text ukončený nulou; nesmí být NULL.
 * @return true = délka je násobek 4, znaky jsou jen `A`-`Z`, `a`-`z`, `0`-`9`, `+`, `/`
 *         a nejvýš dva znaky `=` jen na konci (`x=` nebo `==` v poslední čtveřici).
 *         Prázdný text je platný (0 bajtů).
 */
static bool pcg_project_b64_strict(const char *t)
{
    const size_t len = strlen(t);
    if (len % 4u != 0u) return false;
    size_t pad = 0;
    if (len >= 1u && t[len - 1u] == '=') pad = (len >= 2u && t[len - 2u] == '=') ? 2u : 1u;
    for (size_t i = 0; i < len - pad; i++) {
        const char c = t[i];
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '+' || c == '/';
        if (!ok) return false; /* i '=' uprostřed nebo třetí '=' od konce */
    }
    return true;
}

/**
 * @brief Dekóduje člen base64 přesně dané délky.
 * @param o    Objekt; NULL = chyba.
 * @param name Jméno členu.
 * @param[out] dst Cíl @p len bajtů (zapíše se jen při úspěchu).
 * @param len  Požadovaná délka dat po dekódování.
 * @return false = člen chybí, není text, není přísně platné base64 (pcg_project_b64_strict()),
 *         nebo dekódovaná data nemají přesně @p len bajtů.
 */
static bool pcg_project_get_b64(JsonObject *o, const char *name, uint8_t *dst, size_t len)
{
    const char *t = o ? pcg_project_get_str(o, name) : NULL;
    if (!t || !pcg_project_b64_strict(t)) return false;
    gsize n = 0;
    guchar *data = g_base64_decode(t, &n);
    const bool ok = data && n == len;
    if (ok) memcpy(dst, data, len);
    g_free(data);
    return ok;
}

/**
 * @brief Přečte jeden sprite.
 * @param n   Uzel položky pole `sprites`.
 * @param[out] s Sprite.
 * @return false = neplatný sprite (není objekt, jméno, rozměr, počet nebo hodnota buněk).
 */
static bool pcg_project_read_sprite(JsonNode *n, st_PCG_SPRITE *s)
{
    if (!n || !JSON_NODE_HOLDS_OBJECT(n)) return false;
    JsonObject *o = json_node_get_object(n);
    const char *name = pcg_project_get_str(o, "name");
    gint64 w = 0, h = 0;
    if (!name || !pcg_project_get_int(o, "width", &w) || !pcg_project_get_int(o, "height", &h)) return false;
    if (w < 1 || w > PCG_SPRITE_W_MAX || h < 1 || h > PCG_SPRITE_H_MAX) return false;
    if (!mz1500_pcg_sprite_init(s, name, (unsigned)w, (unsigned)h)) return false;
    JsonNode *cn = json_object_get_member(o, "cells");
    if (!cn || !JSON_NODE_HOLDS_ARRAY(cn)) return false;
    JsonArray *ca = json_node_get_array(cn);
    if (json_array_get_length(ca) != (guint)(w * h)) return false;
    for (guint i = 0; i < (guint)(w * h); i++) {
        JsonNode *e = json_array_get_element(ca, i);
        if (!e || !JSON_NODE_HOLDS_VALUE(e) || json_node_get_value_type(e) != G_TYPE_INT64) return false;
        const gint64 v = json_node_get_int(e);
        if (v < PCG_SPRITE_EMPTY || v >= MZ1500_PCG_CHARS) return false;
        s->cell[i / (guint)w][i % (guint)w] = (int16_t)v;
    }
    return true;
}

/**
 * @brief Přečte člen `sheet` do pracovní kopie.
 * @param root Kořenový objekt.
 * @param[out] w Pracovní kopie (`has_sheet`, `sheet_width`, `sheet_sections`).
 * @return false = `sheet` je, ale je neplatný (vynechá se); true = platný, nebo chybí.
 */
static bool pcg_project_read_sheet(JsonObject *root, st_PCG_PROJECT *w)
{
    w->has_sheet = false;
    if (!json_object_has_member(root, "sheet")) return true;
    JsonObject *o = pcg_project_get_obj(root, "sheet");
    if (!o) return false;
    gint64 width = 0;
    const char *sections = pcg_project_get_str(o, "sections");
    if (!pcg_project_get_int(o, "width", &width) || !sections) return false;
    if (width < PCG_VIEW_WIDTH_MIN || width > PCG_VIEW_WIDTH_MAX) return false;
    st_PCG_VIEW_LAYOUT l;
    memset(&l, 0, sizeof(l));
    if (!mz1500_pcg_view_layout_from_text(&l, sections)) return false;
    l.width = (unsigned)width;
    if (!mz1500_pcg_view_layout_valid(&l)) return false; /* mj. blok širší než arch */
    if (!mz1500_pcg_view_layout_to_text(&l, w->sheet_sections, sizeof(w->sheet_sections))) return false;
    w->sheet_width = (unsigned)width;
    w->has_sheet = true;
    return true;
}

/**
 * @brief Přečte kořenový objekt do pracovní kopie.
 * @param root Kořenový objekt.
 * @param[out] w Pracovní kopie (vynulovaná).
 * @param[out] sheet_bad Sheet byl neplatný a vynechal se.
 * @return Výsledek čtení.
 */
static en_PCG_PROJECT_ERR pcg_project_read(JsonObject *root, st_PCG_PROJECT *w, bool *sheet_bad)
{
    const char *format = pcg_project_get_str(root, "format");
    if (!format || strcmp(format, PCG_PROJECT_FORMAT) != 0) return PCG_PROJECT_ERR_FORMAT;
    gint64 version = 0;
    if (!pcg_project_get_int(root, "version", &version) || version < 1) return PCG_PROJECT_ERR_FORMAT;
    if (version > PCG_PROJECT_VERSION) return PCG_PROJECT_ERR_VERSION;
    const char *machine = pcg_project_get_str(root, "machine");
    if (!machine || strcmp(machine, PCG_PROJECT_MACHINE) != 0) return PCG_PROJECT_ERR_FORMAT;

    JsonObject *pcg = pcg_project_get_obj(root, "pcg");
    for (unsigned i = 0; i < 3; i++) {
        if (!pcg_project_get_b64(pcg, k_plane_names[i], w->plane[i], MZ1500_PCG_PLANE_SIZE)) return PCG_PROJECT_ERR_PCG;
    }

    JsonNode *pn = json_object_get_member(root, "palette");
    if (!pn || !JSON_NODE_HOLDS_ARRAY(pn)) return PCG_PROJECT_ERR_PALETTE;
    JsonArray *pa = json_node_get_array(pn);
    if (json_array_get_length(pa) != 8) return PCG_PROJECT_ERR_PALETTE;
    for (guint i = 0; i < 8; i++) {
        JsonNode *e = json_array_get_element(pa, i);
        if (!e || !JSON_NODE_HOLDS_VALUE(e) || json_node_get_value_type(e) != G_TYPE_INT64) return PCG_PROJECT_ERR_PALETTE;
        const gint64 v = json_node_get_int(e);
        if (v < 0 || v > 7) return PCG_PROJECT_ERR_PALETTE;
        w->palette[i] = (uint8_t)v;
    }
    gint64 f0 = 0;
    if (!pcg_project_get_int(root, "port_f0", &f0) || f0 < 0 || f0 > 255) return PCG_PROJECT_ERR_PALETTE;
    w->port_f0 = (uint8_t)f0;

    if (json_object_has_member(root, "screen")) {
        JsonObject *so = pcg_project_get_obj(root, "screen");
        if (!pcg_project_get_b64(so, "vram", w->vram, PCG_PROJECT_VRAM_SIZE)) return PCG_PROJECT_ERR_SCREEN;
        w->has_screen = true;
    }

    *sheet_bad = !pcg_project_read_sheet(root, w);

    if (json_object_has_member(root, "sprites")) {
        JsonNode *sn = json_object_get_member(root, "sprites");
        if (!sn || !JSON_NODE_HOLDS_ARRAY(sn)) return PCG_PROJECT_ERR_SPRITES;
        JsonArray *sa = json_node_get_array(sn);
        const guint n = json_array_get_length(sa);
        if (n > PCG_SPRITES_MAX) return PCG_PROJECT_ERR_SPRITES;
        for (guint i = 0; i < n; i++) {
            if (!pcg_project_read_sprite(json_array_get_element(sa, i), &w->sprites[i])) return PCG_PROJECT_ERR_SPRITES;
        }
        w->nsprites = n;
    }
    return PCG_PROJECT_OK;
}

en_PCG_PROJECT_ERR mz1500_pcg_project_from_json(const char *text, size_t len, st_PCG_PROJECT *out, bool *sheet_ignored)
{
    if (!text || len == 0 || len > (size_t)G_MAXSSIZE) return PCG_PROJECT_ERR_JSON;
    JsonParser *parser = json_parser_new();
    if (!json_parser_load_from_data(parser, text, (gssize)len, NULL)) {
        g_object_unref(parser);
        return PCG_PROJECT_ERR_JSON;
    }
    JsonNode *root = json_parser_get_root(parser);
    if (!root || !JSON_NODE_HOLDS_OBJECT(root)) {
        g_object_unref(parser);
        return PCG_PROJECT_ERR_JSON;
    }
    /* pracovní kopie na haldě (asi 520 KB); do out až po úspěchu */
    st_PCG_PROJECT *w = g_new0(st_PCG_PROJECT, 1);
    bool sheet_bad = false;
    const en_PCG_PROJECT_ERR e = pcg_project_read(json_node_get_object(root), w, &sheet_bad);
    g_object_unref(parser);
    if (e == PCG_PROJECT_OK) {
        memcpy(out, w, sizeof(*out));
        if (sheet_ignored) *sheet_ignored = sheet_bad;
    }
    g_free(w);
    return e;
}
