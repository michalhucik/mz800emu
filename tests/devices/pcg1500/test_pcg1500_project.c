/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_pcg1500_project.c
 * @brief Testy modulu souboru projektu okna PCG Editor (mz1500_pcg_project.c).
 *
 * Pokrytí:
 *  - zápis a čtení dá shodný projekt (roviny, paleta, port 0F0h, VRAM, rozvržení, sprity);
 *  - projekt jen s povinnými členy, neznámý člen;
 *  - chyby: prázdný text, kořen není objekt, jiný `format`, `machine`, `version` 2, 0
 *    a chybějící, rovina 8191 B, paleta s hodnotou 8 a se 7 položkami, `port_f0` 256,
 *    VRAM 4095 B, sprite 41 x 1, `cells` o jedno kratší, buňka 1024, 257 spritů, prázdné jméno;
 *    po chybě je výstup beze změny;
 *  - neplatný `sheet` projekt neodmítne, jen se vynechá s příznakem.
 *
 * Standalone test s GLib a json-glib; modul nezávisí na emulátoru ani na MZARCH.
 */

#include "unity.h"

#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include <glib.h>

#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_project.h"


/* ===== Fixture ===== */

/** @brief Projekt k zápisu (velká struktura, proto na haldě). */
static st_PCG_PROJECT *g_p;
/** @brief Projekt ze čtení. */
static st_PCG_PROJECT *g_q;
/** @brief Kopie výstupu před čtením (kontrola "po chybě beze změny"). */
static st_PCG_PROJECT *g_before;
/** @brief Base64 tří rovin vzoru (modrá, červená, zelená). */
static char *g_b64[3];

/** @brief Vzor bajtu roviny @p p na offsetu @p i (všechny tři roviny různé). */
static uint8_t pattern(unsigned p, unsigned i)
{
    return (uint8_t)((i * 7u + p * 85u + (i >> 8)) & 0xFFu);
}

void setUp(void)
{
    g_p = g_new0(st_PCG_PROJECT, 1);
    g_q = g_new0(st_PCG_PROJECT, 1);
    g_before = g_new0(st_PCG_PROJECT, 1);
    for (unsigned p = 0; p < 3; p++) {
        for (unsigned i = 0; i < MZ1500_PCG_PLANE_SIZE; i++) g_p->plane[p][i] = pattern(p, i);
        g_b64[p] = g_base64_encode(g_p->plane[p], MZ1500_PCG_PLANE_SIZE);
    }
}

void tearDown(void)
{
    for (unsigned p = 0; p < 3; p++) g_free(g_b64[p]);
    g_free(g_p);
    g_free(g_q);
    g_free(g_before);
}

/** @brief Naplní g_p úplným projektem: paleta, 0F0h, VRAM, rozvržení a dva sprity. */
static void fill_full_project(void)
{
    static const uint8_t k_pal[8] = {0, 3, 5, 7, 1, 2, 4, 6};
    memcpy(g_p->palette, k_pal, 8);
    g_p->port_f0 = 0x03;
    g_p->has_screen = true;
    for (unsigned i = 0; i < PCG_PROJECT_VRAM_SIZE; i++) g_p->vram[i] = (uint8_t)(i ^ (i >> 4));
    g_p->has_sheet = true;
    g_p->sheet_width = 40;
    snprintf(g_p->sheet_sections, sizeof(g_p->sheet_sections), "%s", "000:1x1;100:2x2c;200:c2,2,16,1");
    g_p->nsprites = 2;
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_init(&g_p->sprites[0], "hero", 2, 2));
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_set_cell(&g_p->sprites[0], 0, 0, 76));
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_set_cell(&g_p->sprites[0], 1, 0, 77));
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_set_cell(&g_p->sprites[0], 0, 1, 108));
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_init(&g_p->sprites[1], "\xC4\x9B\xC5\xA1\xC4\x8D wide", 40, 1)); /* "ěšč wide" */
    TEST_ASSERT_TRUE(mz1500_pcg_sprite_set_cell(&g_p->sprites[1], 39, 0, 1023));
}

/**
 * @brief Členy textu projektu: NULL = výchozí hodnota, "" = člen vynechat, jinak syrový text hodnoty JSON.
 */
typedef struct st_J {
    const char *format, *version, *machine, *pcg, *palette, *port_f0;
    const char *extra; /**< další členy včetně úvodní čárky (NULL = žádné) */
} st_J;

/** @brief Přidá člen do textu (vynechá ho při ""). */
static void add_member(GString *s, bool *first, const char *name, const char *value, const char *def)
{
    const char *v = value ? value : def;
    if (!v[0]) return;
    g_string_append_printf(s, "%s\"%s\": %s", *first ? "" : ", ", name, v);
    *first = false;
}

/** @brief Hodnota `pcg` se třemi rovinami vzoru. */
static char *pcg_value(void)
{
    return g_strdup_printf("{\"blue\": \"%s\", \"red\": \"%s\", \"green\": \"%s\"}", g_b64[0], g_b64[1], g_b64[2]);
}

/** @brief Složí text projektu z členů (uvolnit g_free()). */
static char *mk_json(const st_J *o)
{
    char *pcg = pcg_value();
    GString *s = g_string_new("{");
    bool first = true;
    add_member(s, &first, "format", o->format, "\"mz800emu-pcg-project\"");
    add_member(s, &first, "version", o->version, "1");
    add_member(s, &first, "machine", o->machine, "\"MZ-1500\"");
    add_member(s, &first, "pcg", o->pcg, pcg);
    add_member(s, &first, "palette", o->palette, "[0, 1, 2, 3, 4, 5, 6, 7]");
    add_member(s, &first, "port_f0", o->port_f0, "1");
    if (o->extra) g_string_append(s, o->extra);
    g_string_append(s, "}");
    g_free(pcg);
    return g_string_free(s, FALSE);
}

/** @brief Čtení textu do g_q předvyplněného vzorem 0A5h; vrátí výsledek a při chybě ověří, že se g_q nezměnil. */
static en_PCG_PROJECT_ERR load_checked(const char *text, size_t len)
{
    memset(g_q, 0xA5, sizeof(*g_q));
    memcpy(g_before, g_q, sizeof(*g_q));
    bool ign = false;
    const en_PCG_PROJECT_ERR e = mz1500_pcg_project_from_json(text, len, g_q, &ign);
    if (e != PCG_PROJECT_OK) TEST_ASSERT_EQUAL_MEMORY_MESSAGE(g_before, g_q, sizeof(*g_q), "-- out unchanged after an error");
    return e;
}

/** @brief Složí text z členů a vrátí výsledek čtení (s kontrolou výstupu po chybě). */
static en_PCG_PROJECT_ERR load_j(const st_J *o)
{
    char *t = mk_json(o);
    const en_PCG_PROJECT_ERR e = load_checked(t, strlen(t));
    g_free(t);
    return e;
}


/* ===== Testy ===== */

/** @brief Zápis a čtení úplného projektu dá shodnou strukturu. */
static void test_roundtrip_full(void)
{
    fill_full_project();
    char *json = mz1500_pcg_project_to_json(g_p);
    TEST_ASSERT_NOT_NULL(json);
    TEST_ASSERT_NOT_NULL(strstr(json, "mz800emu-pcg-project"));
    TEST_ASSERT_NOT_NULL(strstr(json, "\n  \"version\" : 1")); /* odsazení 2 mezery */
    bool ign = true;
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_OK, mz1500_pcg_project_from_json(json, strlen(json), g_q, &ign));
    TEST_ASSERT_FALSE(ign);
    TEST_ASSERT_EQUAL_MEMORY(g_p->plane, g_q->plane, sizeof(g_p->plane));
    TEST_ASSERT_EQUAL_MEMORY(g_p->palette, g_q->palette, 8);
    TEST_ASSERT_EQUAL_HEX8(0x03, g_q->port_f0);
    TEST_ASSERT_TRUE(g_q->has_screen);
    TEST_ASSERT_EQUAL_MEMORY(g_p->vram, g_q->vram, PCG_PROJECT_VRAM_SIZE);
    TEST_ASSERT_TRUE(g_q->has_sheet);
    TEST_ASSERT_EQUAL_UINT(40, g_q->sheet_width);
    TEST_ASSERT_EQUAL_STRING("000:1x1;100:2x2c;200:c2,2,16,1", g_q->sheet_sections);
    TEST_ASSERT_EQUAL_UINT(2, g_q->nsprites);
    TEST_ASSERT_EQUAL_MEMORY(&g_p->sprites[0], &g_q->sprites[0], sizeof(st_PCG_SPRITE));
    TEST_ASSERT_EQUAL_MEMORY(&g_p->sprites[1], &g_q->sprites[1], sizeof(st_PCG_SPRITE));
    /* buňky v souboru po řádcích, prázdná = -1 */
    TEST_ASSERT_NOT_NULL(strstr(json, "76"));
    g_free(json);
}

/** @brief Projekt jen s povinnými členy se načte s has_screen, has_sheet = false a bez spritů; neznámý člen nevadí. */
static void test_minimal_and_unknown_member(void)
{
    const st_J o = {NULL, NULL, NULL, NULL, NULL, NULL, NULL};
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_OK, load_j(&o));
    TEST_ASSERT_FALSE(g_q->has_screen);
    TEST_ASSERT_FALSE(g_q->has_sheet);
    TEST_ASSERT_EQUAL_UINT(0, g_q->nsprites);
    TEST_ASSERT_EQUAL_MEMORY(g_p->plane, g_q->plane, sizeof(g_p->plane));
    TEST_ASSERT_EQUAL_HEX8(0x01, g_q->port_f0);
    TEST_ASSERT_EQUAL_UINT8(7, g_q->palette[7]);

    const st_J u = {NULL, NULL, NULL, NULL, NULL, NULL, ", \"future\": {\"x\": [1, 2]}, \"note\": \"hi\""};
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_OK, load_j(&u));
}

/** @brief Chyby JSON a formátu: prázdný text, kořen pole, nesmysl, jiný format, machine, version 2, 0 a chybějící. */
static void test_errors_json_and_format(void)
{
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_ERR_JSON, load_checked("", 0));
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_ERR_JSON, load_checked("[]", 2));
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_ERR_JSON, load_checked("not json", 8));
    const st_J f = {"\"other-format\"", NULL, NULL, NULL, NULL, NULL, NULL};
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_ERR_FORMAT, load_j(&f));
    const st_J m = {NULL, NULL, "\"MZ-800\"", NULL, NULL, NULL, NULL};
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_ERR_FORMAT, load_j(&m));
    const st_J v2 = {NULL, "2", NULL, NULL, NULL, NULL, NULL};
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_ERR_VERSION, load_j(&v2));
    const st_J v0 = {NULL, "0", NULL, NULL, NULL, NULL, NULL};
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_ERR_FORMAT, load_j(&v0));
    const st_J vs = {NULL, "\"1\"", NULL, NULL, NULL, NULL, NULL};
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_ERR_FORMAT, load_j(&vs));
    const st_J vm = {NULL, "", NULL, NULL, NULL, NULL, NULL};
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_ERR_FORMAT, load_j(&vm));
}

/** @brief Chyby dat: rovina 8191 B, chybějící rovina, paleta s 8 a se 7 položkami, port_f0 256, VRAM 4095 B. */
static void test_errors_data(void)
{
    uint8_t buf[MZ1500_PCG_PLANE_SIZE];
    memset(buf, 0x11, sizeof(buf));
    char *short_b64 = g_base64_encode(buf, MZ1500_PCG_PLANE_SIZE - 1);
    char *pcg = g_strdup_printf("{\"blue\": \"%s\", \"red\": \"%s\", \"green\": \"%s\"}", g_b64[0], short_b64, g_b64[2]);
    const st_J p1 = {NULL, NULL, NULL, pcg, NULL, NULL, NULL};
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_ERR_PCG, load_j(&p1));
    g_free(pcg);
    pcg = g_strdup_printf("{\"blue\": \"%s\", \"red\": \"%s\"}", g_b64[0], g_b64[1]);
    const st_J p2 = {NULL, NULL, NULL, pcg, NULL, NULL, NULL};
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_ERR_PCG, load_j(&p2));
    g_free(pcg);
    g_free(short_b64);

    const st_J a8 = {NULL, NULL, NULL, NULL, "[0, 1, 2, 3, 4, 5, 6, 8]", NULL, NULL};
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_ERR_PALETTE, load_j(&a8));
    const st_J a7 = {NULL, NULL, NULL, NULL, "[0, 1, 2, 3, 4, 5, 6]", NULL, NULL};
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_ERR_PALETTE, load_j(&a7));
    const st_J f256 = {NULL, NULL, NULL, NULL, NULL, "256", NULL};
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_ERR_PALETTE, load_j(&f256));

    uint8_t vram[PCG_PROJECT_VRAM_SIZE];
    memset(vram, 0x22, sizeof(vram));
    char *v = g_base64_encode(vram, PCG_PROJECT_VRAM_SIZE - 1);
    char *extra = g_strdup_printf(", \"screen\": {\"vram\": \"%s\"}", v);
    const st_J s1 = {NULL, NULL, NULL, NULL, NULL, NULL, extra};
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_ERR_SCREEN, load_j(&s1));
    g_free(extra);
    g_free(v);
}

/**
 * @brief Červená rovina vzoru s textem @p ins vloženým na pozici @p pos base64 a s @p cut znaky uříznutými z konce.
 * @return Hodnota `pcg` (uvolnit g_free()).
 */
static char *pcg_red_edited(size_t pos, const char *ins, size_t cut)
{
    GString *r = g_string_new(g_b64[1]);
    g_string_truncate(r, r->len - cut);
    g_string_insert(r, (gssize)pos, ins);
    char *pcg = g_strdup_printf("{\"blue\": \"%s\", \"red\": \"%s\", \"green\": \"%s\"}", g_b64[0], r->str, g_b64[2]);
    g_string_free(r, TRUE);
    return pcg;
}

/**
 * @brief Base64 se čte přísně: znaky mimo abecedu, chybějící nebo přebytečné doplnění `=`
 *        a `=` uprostřed jsou chyba, ne přeskočené znaky.
 *
 * Nejdřív ověří, že g_base64_decode() sám neplatné znaky přeskočí (proto má modul vlastní
 * kontrolu), pak že projekt s takovou rovinou nebo VRAM odmítne.
 */
static void test_errors_base64_strict(void)
{
    /* knihovna: "QU!JD" dekóduje jako "QUJD" = "ABC" (neplatný znak tiše vynechá) */
    gsize n = 0;
    guchar *d = g_base64_decode("QU!JD", &n);
    TEST_ASSERT_EQUAL_UINT(3, n);
    TEST_ASSERT_EQUAL_MEMORY("ABC", d, 3);
    g_free(d);

    /* rovina 8192 B = 10924 znaků zakončených jedním '=' */
    TEST_ASSERT_EQUAL_UINT(10924, strlen(g_b64[1]));
    TEST_ASSERT_EQUAL_CHAR('=', g_b64[1][10923]);
    TEST_ASSERT_NOT_EQUAL('=', g_b64[1][10922]);

    static const struct {
        size_t pos;
        const char *ins;
        size_t cut;
    } k_bad[] = {
        {100, "!!!!", 0},  /* znaky mimo abecedu (délka zůstane násobkem 4) */
        {100, "\\n", 0},   /* konec řádku uvnitř (v JSON jako \n) */
        {100, " ", 0},     /* mezera uvnitř */
        {0, "", 1},        /* chybí doplnění '=' */
        {10924, "=", 0},   /* přebytečné '=' na konci */
        {100, "====", 0},  /* '=' uprostřed */
        {100, "-_AA", 0},  /* abeceda base64url místo base64 */
    };
    for (size_t i = 0; i < sizeof(k_bad) / sizeof(k_bad[0]); i++) {
        char *pcg = pcg_red_edited(k_bad[i].pos, k_bad[i].ins, k_bad[i].cut);
        const st_J p = {NULL, NULL, NULL, pcg, NULL, NULL, NULL};
        char msg[48];
        snprintf(msg, sizeof(msg), "bad base64 case %u", (unsigned)i);
        TEST_ASSERT_EQUAL_INT_MESSAGE(PCG_PROJECT_ERR_PCG, load_j(&p), msg);
        g_free(pcg);
    }

    /* VRAM 4096 B končí "==": jedno '=' chybí, nebo neplatný znak = chyba obrazovky */
    uint8_t vram[PCG_PROJECT_VRAM_SIZE];
    memset(vram, 0x33, sizeof(vram));
    char *v = g_base64_encode(vram, PCG_PROJECT_VRAM_SIZE);
    const size_t vl = strlen(v);
    TEST_ASSERT_EQUAL_STRING("==", v + vl - 2);
    char *extra = g_strdup_printf(", \"screen\": {\"vram\": \"%s\"}", v);
    const st_J ok = {NULL, NULL, NULL, NULL, NULL, NULL, extra};
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_OK, load_j(&ok));
    g_free(extra);
    v[vl - 1] = '\0';
    extra = g_strdup_printf(", \"screen\": {\"vram\": \"%s\"}", v);
    const st_J s1 = {NULL, NULL, NULL, NULL, NULL, NULL, extra};
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_ERR_SCREEN, load_j(&s1));
    g_free(extra);
    v[vl - 1] = '=';
    v[10] = '*';
    extra = g_strdup_printf(", \"screen\": {\"vram\": \"%s\"}", v);
    const st_J s2 = {NULL, NULL, NULL, NULL, NULL, NULL, extra};
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_ERR_SCREEN, load_j(&s2));
    g_free(extra);
    g_free(v);
}

/** @brief Chyby spritů: 41 x 1, cells o jedno kratší, buňka 1024, prázdné jméno, 257 spritů. */
static void test_errors_sprites(void)
{
    static const char *const k_bad[] = {
        ", \"sprites\": [{\"name\": \"a\", \"width\": 41, \"height\": 1, \"cells\": []}]",
        ", \"sprites\": [{\"name\": \"a\", \"width\": 2, \"height\": 1, \"cells\": [1]}]",
        ", \"sprites\": [{\"name\": \"a\", \"width\": 1, \"height\": 1, \"cells\": [1024]}]",
        ", \"sprites\": [{\"name\": \"\", \"width\": 1, \"height\": 1, \"cells\": [1]}]",
        ", \"sprites\": {}",
    };
    for (size_t i = 0; i < sizeof(k_bad) / sizeof(k_bad[0]); i++) {
        const st_J o = {NULL, NULL, NULL, NULL, NULL, NULL, k_bad[i]};
        TEST_ASSERT_EQUAL_INT_MESSAGE(PCG_PROJECT_ERR_SPRITES, load_j(&o), k_bad[i]);
    }

    /* 256 spritů projde, 257 ne */
    GString *s = g_string_new(", \"sprites\": [");
    for (unsigned i = 0; i < PCG_SPRITES_MAX; i++)
        g_string_append_printf(s, "%s{\"name\": \"s%u\", \"width\": 1, \"height\": 1, \"cells\": [-1]}", i ? ", " : "", i);
    char *ok_extra = g_strdup_printf("%s]", s->str);
    const st_J o256 = {NULL, NULL, NULL, NULL, NULL, NULL, ok_extra};
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_OK, load_j(&o256));
    TEST_ASSERT_EQUAL_UINT(PCG_SPRITES_MAX, g_q->nsprites);
    g_string_append(s, ", {\"name\": \"last\", \"width\": 1, \"height\": 1, \"cells\": [-1]}]");
    const st_J o257 = {NULL, NULL, NULL, NULL, NULL, NULL, s->str};
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_ERR_SPRITES, load_j(&o257));
    g_free(ok_extra);
    g_string_free(s, TRUE);
}

/** @brief Neplatný sheet (šířka 1, chybné úseky, blok širší než arch) se vynechá s příznakem; projekt se načte. */
static void test_invalid_sheet_ignored(void)
{
    static const char *const k_sheets[] = {
        ", \"sheet\": {\"width\": 1, \"sections\": \"000:1x1\"}",
        ", \"sheet\": {\"width\": 32, \"sections\": \"bad\"}",
        ", \"sheet\": {\"width\": 2, \"sections\": \"000:c4,1,1,1\"}",
        ", \"sheet\": 5",
    };
    for (size_t i = 0; i < sizeof(k_sheets) / sizeof(k_sheets[0]); i++) {
        const st_J o = {NULL, NULL, NULL, NULL, NULL, NULL, k_sheets[i]};
        char *t = mk_json(&o);
        bool ign = false;
        TEST_ASSERT_EQUAL_INT_MESSAGE(PCG_PROJECT_OK, mz1500_pcg_project_from_json(t, strlen(t), g_q, &ign), k_sheets[i]);
        TEST_ASSERT_TRUE_MESSAGE(ign, k_sheets[i]);
        TEST_ASSERT_FALSE(g_q->has_sheet);
        g_free(t);
    }
    /* platný sheet příznak nenastaví */
    const st_J good = {NULL, NULL, NULL, NULL, NULL, NULL, ", \"sheet\": {\"width\": 16, \"sections\": \"000:2x2r\"}"};
    char *t = mk_json(&good);
    bool ign = true;
    TEST_ASSERT_EQUAL_INT(PCG_PROJECT_OK, mz1500_pcg_project_from_json(t, strlen(t), g_q, &ign));
    TEST_ASSERT_FALSE(ign);
    TEST_ASSERT_TRUE(g_q->has_sheet);
    TEST_ASSERT_EQUAL_UINT(16, g_q->sheet_width);
    TEST_ASSERT_EQUAL_STRING("000:2x2r", g_q->sheet_sections);
    g_free(t);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_roundtrip_full);
    RUN_TEST(test_minimal_and_unknown_member);
    RUN_TEST(test_errors_json_and_format);
    RUN_TEST(test_errors_data);
    RUN_TEST(test_errors_base64_strict);
    RUN_TEST(test_errors_sprites);
    RUN_TEST(test_invalid_sheet_ignored);
    return UNITY_END();
}
