/**
 * @file test_replay_format.c
 * @brief Unit testy formátu záznamu vstupů `.mzr` (replay_format.c).
 *
 * Pokrývá: převod událostí na `inputs.jsonl` a zpět (všechny druhy
 * a polohy), kontroly čtení (pořadí snímků, chybějící `end`, událost za
 * `end`, neznámý druh, špatná matice), zápis a čtení celého souboru
 * včetně hashů a varování, odmítnutí cizího souboru a jiné verze;
 * média (vložená i jen s hashem), stav kazety, RTC a typy joysticku
 * v manifestu, sloupce hashů podle hlavičky (starší záznam bez `periph`)
 * a odmítnutí poškozeného média; událost sítě karty `unicard_net` (data
 * base64, kontroly, strop součtu dat při načtení) a stav sítě v manifestu
 * (chybějící klíč = kabel 0); verze formátu 1 a 2 podle položky ROM disku
 * (test_romdisk_format_version()) a 3 podle karty GIDE (test_gide_version_written(),
 * test_gide_reader_rejects()).
 *
 * Licence: GPLv3
 */

#include "mztest.h"
#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>

#include "emulator/replay_format.h"
#include "emulator/snapshot/snapshot_io.h"

/** @brief Dočasný adresář testu (g_dir_make_tmp), smaže tearDown(). */
static char *s_tmpdir = NULL;

void setUp(void)
{
    s_tmpdir = g_dir_make_tmp("replay_fmt_XXXXXX", NULL);
}

void tearDown(void)
{
    if (s_tmpdir)
    {
        GDir *dir = g_dir_open(s_tmpdir, 0, NULL);
        if (dir)
        {
            const char *name;
            while ((name = g_dir_read_name(dir)) != NULL)
            {
                char *p = g_build_filename(s_tmpdir, name, NULL);
                g_remove(p);
                g_free(p);
            };
            g_dir_close(dir);
        };
        g_rmdir(s_tmpdir);
        g_free(s_tmpdir);
        s_tmpdir = NULL;
    };
}


/** @brief Záznam se vzorovou událostí od každého druhu. */
static st_REPLAY_DATA *make_sample(void)
{
    st_REPLAY_DATA *d = replay_data_new();
    d->emulator_version = g_strdup("test");
    d->platform = g_strdup("mz800");
    d->screen_ticks = 354432;
    d->frames = 120;

    st_REPLAY_EVENT ev;
    memset(&ev, 0, sizeof(ev));
    ev.frame = 0;
    ev.kind = REPLAY_EV_KBD;
    ev.at = REPLAY_AT_BOUNDARY;
    memset(ev.kbd, 0xFF, sizeof(ev.kbd));
    ev.kbd[3] = 0xF7;
    replay_data_add_event(d, &ev);

    memset(&ev, 0, sizeof(ev));
    ev.frame = 10;
    ev.kind = REPLAY_EV_JOY;
    ev.joy_port = 1;
    ev.joy_state = 0xFE;
    replay_data_add_event(d, &ev);

    memset(&ev, 0, sizeof(ev));
    ev.frame = 20;
    ev.kind = REPLAY_EV_AUTOTYPE;
    ev.text = (char *)"LOAD \"x\"\n";
    ev.kd_ms = 20;
    ev.ku_ms = 30;
    replay_data_add_event(d, &ev);

    memset(&ev, 0, sizeof(ev));
    ev.frame = 20;
    ev.kind = REPLAY_EV_DBG;
    ev.at = REPLAY_AT_DRAIN;
    ev.cmd = (char *)"mem_write";
    ev.args_json = (char *)"{\"addr\":4660,\"data\":\"3e01\"}";
    replay_data_add_event(d, &ev);

    memset(&ev, 0, sizeof(ev));
    ev.frame = 50;
    ev.kind = REPLAY_EV_RESET;
    ev.at = REPLAY_AT_PAUSE;
    replay_data_add_event(d, &ev);

    memset(&ev, 0, sizeof(ev));
    ev.frame = 60;
    ev.kind = REPLAY_EV_CMT;
    ev.cmd = (char *)"seek";
    ev.arg = 3;
    replay_data_add_event(d, &ev);

    memset(&ev, 0, sizeof(ev));
    ev.frame = 61;
    ev.kind = REPLAY_EV_CMT;
    ev.at = REPLAY_AT_PAUSE;
    ev.cmd = (char *)"record";
    ev.text = (char *)"C:/tmp/out.wav";
    replay_data_add_event(d, &ev);

    memset(&ev, 0, sizeof(ev));
    ev.frame = 70;
    ev.kind = REPLAY_EV_CMTHACK;
    ev.arg = -1;
    ev.text = (char *)"game.mzf";
    replay_data_add_event(d, &ev);
    return d;
}


/* Události projdou převodem na JSONL a zpět beze změny. */
void test_inputs_roundtrip(void)
{
    st_REPLAY_DATA *d = make_sample();
    TEST_ASSERT_TRUE(d->has_debugger_events);
    char *text = replay_data_inputs_to_jsonl(d);
    TEST_ASSERT_NOT_NULL(strstr(text, "{\"f\":120,\"k\":\"end\"}\n"));

    st_REPLAY_DATA *r = replay_data_new();
    char *err = NULL;
    TEST_ASSERT_TRUE_MESSAGE(replay_data_inputs_from_jsonl(r, text, &err), err ? err : "");
    TEST_ASSERT_EQUAL_UINT32(120, r->frames);
    TEST_ASSERT_EQUAL_UINT(d->events->len, r->events->len);
    TEST_ASSERT_TRUE(r->has_debugger_events);

    st_REPLAY_EVENT *e0 = &g_array_index(r->events, st_REPLAY_EVENT, 0);
    TEST_ASSERT_EQUAL_INT(REPLAY_EV_KBD, e0->kind);
    TEST_ASSERT_EQUAL_HEX8(0xF7, e0->kbd[3]);
    TEST_ASSERT_EQUAL_HEX8(0xFF, e0->kbd[9]);

    st_REPLAY_EVENT *e1 = &g_array_index(r->events, st_REPLAY_EVENT, 1);
    TEST_ASSERT_EQUAL_INT(REPLAY_EV_JOY, e1->kind);
    TEST_ASSERT_EQUAL_UINT8(1, e1->joy_port);
    TEST_ASSERT_EQUAL_HEX8(0xFE, e1->joy_state);

    st_REPLAY_EVENT *e2 = &g_array_index(r->events, st_REPLAY_EVENT, 2);
    TEST_ASSERT_EQUAL_STRING("LOAD \"x\"\n", e2->text);
    TEST_ASSERT_EQUAL_UINT32(30, e2->ku_ms);

    st_REPLAY_EVENT *e3 = &g_array_index(r->events, st_REPLAY_EVENT, 3);
    TEST_ASSERT_EQUAL_INT(REPLAY_AT_DRAIN, e3->at);
    TEST_ASSERT_EQUAL_STRING("mem_write", e3->cmd);
    TEST_ASSERT_NOT_NULL(strstr(e3->args_json, "\"addr\":4660"));

    st_REPLAY_EVENT *e4 = &g_array_index(r->events, st_REPLAY_EVENT, 4);
    TEST_ASSERT_EQUAL_INT(REPLAY_EV_RESET, e4->kind);
    TEST_ASSERT_EQUAL_INT(REPLAY_AT_PAUSE, e4->at);
    TEST_ASSERT_EQUAL_UINT32(50, e4->frame);

    st_REPLAY_EVENT *e5 = &g_array_index(r->events, st_REPLAY_EVENT, 5);
    TEST_ASSERT_EQUAL_INT(REPLAY_EV_CMT, e5->kind);
    TEST_ASSERT_EQUAL_STRING("seek", e5->cmd);
    TEST_ASSERT_EQUAL_INT32(3, e5->arg);
    TEST_ASSERT_NULL(e5->text);

    st_REPLAY_EVENT *e6 = &g_array_index(r->events, st_REPLAY_EVENT, 6);
    TEST_ASSERT_EQUAL_STRING("record", e6->cmd);
    TEST_ASSERT_EQUAL_STRING("C:/tmp/out.wav", e6->text);
    TEST_ASSERT_EQUAL_INT(REPLAY_AT_PAUSE, e6->at);

    st_REPLAY_EVENT *e7 = &g_array_index(r->events, st_REPLAY_EVENT, 7);
    TEST_ASSERT_EQUAL_INT(REPLAY_EV_CMTHACK, e7->kind);
    TEST_ASSERT_EQUAL_INT32(-1, e7->arg);
    TEST_ASSERT_EQUAL_STRING("game.mzf", e7->text);

    g_free(err);
    g_free(text);
    replay_data_free(r);
    replay_data_free(d);
}


/** @brief true = text se načíst nepodaří a chyba obsahuje @p needle. */
static bool inputs_fail_with(const char *text, const char *needle)
{
    st_REPLAY_DATA *r = replay_data_new();
    char *err = NULL;
    bool ok = replay_data_inputs_from_jsonl(r, text, &err);
    bool match = !ok && err && strstr(err, needle) != NULL && r->events->len == 0;
    if (!match) TEST_MESSAGE(err ? err : "(no error)");
    g_free(err);
    replay_data_free(r);
    return match;
}


/* Čtení odmítne vadné soubory událostí s číslem řádku. */
void test_inputs_rejects_invalid(void)
{
    TEST_ASSERT_TRUE(inputs_fail_with("{\"f\":5,\"at\":\"b\",\"k\":\"reset\"}\n", "missing \"end\""));
    TEST_ASSERT_TRUE(inputs_fail_with("{\"f\":5,\"at\":\"b\",\"k\":\"reset\"}\n{\"f\":3,\"k\":\"end\"}\n",
                                      "line 2: frame 3 is before frame 5"));
    TEST_ASSERT_TRUE(inputs_fail_with("{\"f\":5,\"k\":\"end\"}\n{\"f\":6,\"at\":\"b\",\"k\":\"reset\"}\n",
                                      "line 2: event after"));
    TEST_ASSERT_TRUE(inputs_fail_with("{\"f\":1,\"at\":\"b\",\"k\":\"nope\"}\n{\"f\":2,\"k\":\"end\"}\n",
                                      "line 1: unknown event kind"));
    TEST_ASSERT_TRUE(inputs_fail_with("{\"f\":1,\"at\":\"b\",\"k\":\"kbd\",\"m\":[1,2]}\n{\"f\":2,\"k\":\"end\"}\n",
                                      "10 items"));
    TEST_ASSERT_TRUE(inputs_fail_with("{\"f\":1,\"at\":\"x\",\"k\":\"reset\"}\n{\"f\":2,\"k\":\"end\"}\n",
                                      "unknown \"at\""));
    TEST_ASSERT_TRUE(inputs_fail_with("{\"f\":1,\"at\":\"d\",\"k\":\"dbg\",\"cmd\":\"x\"}\n{\"f\":2,\"k\":\"end\"}\n",
                                      "\"args\""));
    TEST_ASSERT_TRUE(inputs_fail_with("not json\n", "line 1"));
    TEST_ASSERT_TRUE(inputs_fail_with("{\"f\":1,\"at\":\"b\",\"k\":\"cmt\",\"v\":0}\n{\"f\":2,\"k\":\"end\"}\n",
                                      "\"op\""));
    TEST_ASSERT_TRUE(inputs_fail_with("{\"f\":1,\"at\":\"b\",\"k\":\"cmthack\",\"media\":-2}\n{\"f\":2,\"k\":\"end\"}\n",
                                      "\"media\""));
}


/* Prázdné řádky a konec bez nového řádku nevadí. */
void test_inputs_tolerates_blank_lines(void)
{
    st_REPLAY_DATA *r = replay_data_new();
    char *err = NULL;
    TEST_ASSERT_TRUE(replay_data_inputs_from_jsonl(r, "\n\n{\"f\":2,\"at\":\"b\",\"k\":\"reset\"}\n\n{\"f\":7,\"k\":\"end\"}", &err));
    TEST_ASSERT_EQUAL_UINT(1, r->events->len);
    TEST_ASSERT_EQUAL_UINT32(7, r->frames);
    g_free(err);
    replay_data_free(r);
}


/* Celý soubor .mzr: manifest, snapshot, události, hashe a varování. */
void test_file_roundtrip(void)
{
    st_REPLAY_DATA *d = make_sample();
    uint8_t snap[300];
    for (int i = 0; i < 300; i++) snap[i] = (uint8_t)(i * 7);
    d->start_snapshot = g_memdup2(snap, sizeof(snap));
    d->start_snapshot_size = sizeof(snap);
    d->hash_interval = 25;
    d->description = g_strdup("popis");
    d->final_hash = true;
    replay_data_add_warning(d, "host joystick is not recorded");
    replay_data_add_warning(d, "host joystick is not recorded");

    st_REPLAY_HASH_ROW row;
    memset(&row, 0, sizeof(row));
    row.frame = 0;
    row.ticks = 12345678901ULL;
    memset(row.part[REPLAY_HASH_RAM], 'a', REPLAY_HASH_HEX_LEN);
    replay_data_add_hash(d, &row);
    row.frame = 100;
    memset(row.part[REPLAY_HASH_CPU], '0', REPLAY_HASH_HEX_LEN);
    replay_data_add_hash(d, &row);

    char *path = g_build_filename(s_tmpdir, "a.mzr", NULL);
    char *err = NULL;
    TEST_ASSERT_TRUE_MESSAGE(replay_data_write(d, path, &err), err ? err : "");

    st_REPLAY_DATA *r = replay_data_read(path, &err);
    TEST_ASSERT_NOT_NULL_MESSAGE(r, err ? err : "");
    TEST_ASSERT_EQUAL_STRING("mz800", r->platform);
    TEST_ASSERT_EQUAL_UINT32(354432, r->screen_ticks);
    TEST_ASSERT_EQUAL_UINT32(120, r->frames);
    TEST_ASSERT_EQUAL_UINT32(25, r->hash_interval);
    TEST_ASSERT_EQUAL_STRING("popis", r->description);
    TEST_ASSERT_TRUE(r->final_hash);
    TEST_ASSERT_TRUE(r->has_debugger_events);
    TEST_ASSERT_EQUAL_UINT(1, r->warnings->len);
    TEST_ASSERT_EQUAL_size_t(sizeof(snap), r->start_snapshot_size);
    TEST_ASSERT_EQUAL_MEMORY(snap, r->start_snapshot, sizeof(snap));
    TEST_ASSERT_EQUAL_UINT(8, r->events->len);
    TEST_ASSERT_EQUAL_UINT(2, r->hashes->len);
    st_REPLAY_HASH_ROW *h0 = &g_array_index(r->hashes, st_REPLAY_HASH_ROW, 0);
    TEST_ASSERT_EQUAL_UINT64(12345678901ULL, h0->ticks);
    TEST_ASSERT_EQUAL_size_t(REPLAY_HASH_HEX_LEN, strlen(h0->part[REPLAY_HASH_RAM]));
    TEST_ASSERT_EQUAL_STRING("", h0->part[REPLAY_HASH_CPU]);
    st_REPLAY_HASH_ROW *h1 = &g_array_index(r->hashes, st_REPLAY_HASH_ROW, 1);
    TEST_ASSERT_EQUAL_UINT32(100, h1->frame);
    TEST_ASSERT_EQUAL_CHAR('0', h1->part[REPLAY_HASH_CPU][0]);

    /* Dočasný soubor po atomickém zápisu nezůstal. */
    char *tmp = g_strdup_printf("%s.tmp", path);
    TEST_ASSERT_FALSE(g_file_test(tmp, G_FILE_TEST_EXISTS));

    g_free(tmp);
    g_free(err);
    g_free(path);
    replay_data_free(r);
    replay_data_free(d);
}


/* Média (vložené i jen s hashem), kazeta, RTC, joystick a část periph. */
void test_file_media_roundtrip(void)
{
    st_REPLAY_DATA *d = make_sample();
    uint8_t snap[16] = { 1, 2, 3 };
    d->start_snapshot = g_memdup2(snap, sizeof(snap));
    d->start_snapshot_size = sizeof(snap);
    d->rtc_base = g_strdup("2026-10-19T08:00:00");
    d->cmt_json = g_strdup("{\"block\":2,\"speed\":1}");
    d->joy_type[0] = 2;
    d->joy_type[1] = 0;
    d->devbus_conflict = g_strdup("and");
    d->devbus_bus_idle = g_strdup("const:0x7e");

    uint8_t dsk[1000];
    for (int i = 0; i < 1000; i++) dsk[i] = (uint8_t)(i * 13);
    TEST_ASSERT_EQUAL_INT(0, replay_data_add_media(d, "fdc0.1", "game.dsk", dsk, sizeof(dsk), NULL, false));
    char sha[REPLAY_HASH_HEX_LEN + 1];
    replay_sha256_hex((const uint8_t *)"big", 3, sha);
    TEST_ASSERT_EQUAL_INT(1, replay_data_add_media(d, "ide8.0", "hdd.img", NULL, 300000000ULL, sha, true));
    TEST_ASSERT_EQUAL_INT(2, replay_data_add_media(d, "cmt", "tape.mzf", (const uint8_t *)"", 0, NULL, true));
    TEST_ASSERT_EQUAL_UINT64(1000, replay_data_embedded_size(d));

    st_REPLAY_HASH_ROW row;
    memset(&row, 0, sizeof(row));
    memset(row.part[REPLAY_HASH_PERIPH], 'c', REPLAY_HASH_HEX_LEN);
    replay_data_add_hash(d, &row);

    char *path = g_build_filename(s_tmpdir, "m.mzr", NULL);
    char *err = NULL;
    TEST_ASSERT_TRUE_MESSAGE(replay_data_write(d, path, &err), err ? err : "");
    st_REPLAY_DATA *r = replay_data_read(path, &err);
    TEST_ASSERT_NOT_NULL_MESSAGE(r, err ? err : "");

    TEST_ASSERT_EQUAL_STRING("2026-10-19T08:00:00", r->rtc_base);
    TEST_ASSERT_NOT_NULL(strstr(r->cmt_json, "\"block\":2"));
    TEST_ASSERT_EQUAL_INT(2, r->joy_type[0]);
    TEST_ASSERT_EQUAL_INT(0, r->joy_type[1]);
    TEST_ASSERT_EQUAL_STRING("and", r->devbus_conflict);
    TEST_ASSERT_EQUAL_STRING("const:0x7e", r->devbus_bus_idle);
    TEST_ASSERT_TRUE(r->media_known);
    TEST_ASSERT_EQUAL_UINT(3, r->media->len);

    const st_REPLAY_MEDIA *m = replay_data_find_media(r, "fdc0.1");
    TEST_ASSERT_NOT_NULL(m);
    TEST_ASSERT_EQUAL_STRING("game.dsk", m->name);
    TEST_ASSERT_EQUAL_UINT64(1000, m->size);
    TEST_ASSERT_NOT_NULL(m->data);
    TEST_ASSERT_EQUAL_MEMORY(dsk, m->data, sizeof(dsk));
    TEST_ASSERT_FALSE(m->readonly);

    m = replay_data_find_media(r, "ide8.0");
    TEST_ASSERT_NOT_NULL(m);
    TEST_ASSERT_NULL(m->data);
    TEST_ASSERT_EQUAL_UINT64(300000000ULL, m->size);
    TEST_ASSERT_EQUAL_STRING(sha, m->sha256);
    TEST_ASSERT_TRUE(m->readonly);

    m = replay_data_find_media(r, "cmt");
    TEST_ASSERT_NOT_NULL(m);
    TEST_ASSERT_NOT_NULL(m->data);
    TEST_ASSERT_EQUAL_UINT64(0, m->size);
    TEST_ASSERT_NULL(replay_data_find_media(r, "qd"));

    st_REPLAY_HASH_ROW *h0 = &g_array_index(r->hashes, st_REPLAY_HASH_ROW, 0);
    TEST_ASSERT_EQUAL_CHAR('c', h0->part[REPLAY_HASH_PERIPH][0]);

    g_free(err);
    g_free(path);
    replay_data_free(r);
    replay_data_free(d);
}


/* Slot médií: neplatné jméno se odmítne, stejný slot se nahradí. */
void test_media_slots(void)
{
    st_REPLAY_DATA *d = replay_data_new();
    TEST_ASSERT_FALSE(d->media_known);
    TEST_ASSERT_EQUAL_INT(-1, replay_data_add_media(d, "../x", NULL, (const uint8_t *)"a", 1, NULL, false));
    TEST_ASSERT_EQUAL_INT(-1, replay_data_add_media(d, "a/b", NULL, (const uint8_t *)"a", 1, NULL, false));
    TEST_ASSERT_EQUAL_INT(-1, replay_data_add_media(d, "qd", NULL, NULL, 1, "nothex", false));
    TEST_ASSERT_EQUAL_INT(0, replay_data_add_media(d, "qd", "a", (const uint8_t *)"a", 1, NULL, false));
    TEST_ASSERT_EQUAL_INT(0, replay_data_add_media(d, "qd", "b", (const uint8_t *)"bb", 2, NULL, false));
    TEST_ASSERT_EQUAL_UINT(1, d->media->len);
    TEST_ASSERT_EQUAL_STRING("b", replay_data_find_media(d, "qd")->name);
    TEST_ASSERT_TRUE(d->media_known);
    replay_data_free(d);
}


/* Zápis bez startovního snapshotu selže a nic nevytvoří. */
void test_write_replaces_target(void)
{
    st_REPLAY_DATA *d = replay_data_new();
    static const uint8_t k_snap[] = { 'P', 'K' };
    d->start_snapshot = g_memdup2(k_snap, sizeof(k_snap));
    d->start_snapshot_size = sizeof(k_snap);
    char *path = g_build_filename(s_tmpdir, "t.mzr", NULL);
    char *tmp = g_strdup_printf("%s.tmp", path);
    char *err = NULL;
    TEST_ASSERT_TRUE(g_file_set_contents(path, "old", 3, NULL));
    TEST_ASSERT_TRUE_MESSAGE(replay_data_write(d, path, &err), err ? err : "");
    TEST_ASSERT_FALSE(g_file_test(tmp, G_FILE_TEST_EXISTS));
    char *data = NULL;
    gsize len = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(path, &data, &len, NULL));
    TEST_ASSERT_TRUE(len > 3 && memcmp(data, "PK", 2) == 0);
    g_free(data);

    /* cíl, který přepsat nejde (prázdný adresář), zůstane */
    g_remove(path);
    TEST_ASSERT_EQUAL_INT(0, g_mkdir(path, 0755));
    TEST_ASSERT_FALSE(replay_data_write(d, path, &err));
    TEST_ASSERT_NOT_NULL(err);
    TEST_ASSERT_TRUE(g_file_test(path, G_FILE_TEST_IS_DIR));
    TEST_ASSERT_FALSE(g_file_test(tmp, G_FILE_TEST_EXISTS));
    g_rmdir(path);
    g_free(err);
    g_free(tmp);
    g_free(path);
    replay_data_free(d);
}


void test_write_requires_snapshot(void)
{
    st_REPLAY_DATA *d = make_sample();
    char *path = g_build_filename(s_tmpdir, "b.mzr", NULL);
    char *err = NULL;
    TEST_ASSERT_FALSE(replay_data_write(d, path, &err));
    TEST_ASSERT_NOT_NULL(err);
    TEST_ASSERT_FALSE(g_file_test(path, G_FILE_TEST_EXISTS));
    g_free(err);
    g_free(path);
    replay_data_free(d);
}


/** @brief Vytvoří ZIP s danými soubory (jméno, obsah; NULL ukončuje). */
static void write_zip(const char *path, const char *const *entries)
{
    snapshot_io_t *io = snapshot_io_open_write(path, 6);
    TEST_ASSERT_NOT_NULL(io);
    for (int i = 0; entries[i]; i += 2)
    {
        TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_write_bin(io, entries[i], (const uint8_t *)entries[i + 1],
                                                                 strlen(entries[i + 1])));
    };
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_commit(io, true));
}


/* Cizí ZIP, jiná verze a chybějící soubor se odmítnou. */
void test_read_rejects_foreign(void)
{
    char *path = g_build_filename(s_tmpdir, "c.mzr", NULL);
    char *err = NULL;

    const char *const no_manifest[] = { "start.mzs", "x", "inputs.jsonl", "{\"f\":0,\"k\":\"end\"}", "hashes.csv", "h", NULL };
    write_zip(path, no_manifest);
    TEST_ASSERT_NULL(replay_data_read(path, &err));
    TEST_ASSERT_NOT_NULL(strstr(err, "manifest.json"));

    const char *const other_version[] = { "manifest.json", "{\"format\":\"mz800emu-replay\",\"version\":99}",
                                          "start.mzs", "x", "inputs.jsonl", "{\"f\":0,\"k\":\"end\"}",
                                          "hashes.csv", "frame\n", NULL };
    write_zip(path, other_version);
    TEST_ASSERT_NULL(replay_data_read(path, &err));
    TEST_ASSERT_NOT_NULL(strstr(err, "unsupported version"));

    const char *const other_format[] = { "manifest.json", "{\"format\":\"something\",\"version\":1}",
                                         "start.mzs", "x", "inputs.jsonl", "{\"f\":0,\"k\":\"end\"}",
                                         "hashes.csv", "frame\n", NULL };
    write_zip(path, other_format);
    TEST_ASSERT_NULL(replay_data_read(path, &err));
    TEST_ASSERT_NOT_NULL(strstr(err, "not a mz800emu-replay"));

    const char *const hash_after_end[] = { "manifest.json", "{\"format\":\"mz800emu-replay\",\"version\":1}",
                                           "start.mzs", "x", "inputs.jsonl", "{\"f\":10,\"k\":\"end\"}",
                                           "hashes.csv", "frame,ticks,cpu,ram,memext,vram,pcg\n11,0,,,,,\n", NULL };
    write_zip(path, hash_after_end);
    TEST_ASSERT_NULL(replay_data_read(path, &err));
    TEST_ASSERT_NOT_NULL(strstr(err, "after the end"));

    const char *const bad_column[] = { "manifest.json", "{\"format\":\"mz800emu-replay\",\"version\":1}",
                                       "start.mzs", "x", "inputs.jsonl", "{\"f\":10,\"k\":\"end\"}",
                                       "hashes.csv", "frame,ticks,cpu,nope\n", NULL };
    write_zip(path, bad_column);
    TEST_ASSERT_NULL(replay_data_read(path, &err));
    TEST_ASSERT_NOT_NULL(strstr(err, "'nope'"));

    /* Vložené médium, jehož obsah neodpovídá SHA-256 z manifestu. */
    char sha[REPLAY_HASH_HEX_LEN + 1];
    replay_sha256_hex((const uint8_t *)"abc", 3, sha);
    char *manifest = g_strdup_printf("{\"format\":\"mz800emu-replay\",\"version\":1,\"media\":["
                                     "{\"slot\":\"fdc0.0\",\"size\":3,\"sha256\":\"%s\",\"embedded\":true}]}", sha);
    const char *const bad_media[] = { "manifest.json", manifest, "start.mzs", "x",
                                      "inputs.jsonl", "{\"f\":10,\"k\":\"end\"}",
                                      "hashes.csv", "frame,ticks\n", "media/fdc0.0.bin", "abd", NULL };
    write_zip(path, bad_media);
    TEST_ASSERT_NULL(replay_data_read(path, &err));
    TEST_ASSERT_NOT_NULL(strstr(err, "media/fdc0.0.bin"));

    /* Chybějící entry vloženého média. */
    const char *const missing_media[] = { "manifest.json", manifest, "start.mzs", "x",
                                          "inputs.jsonl", "{\"f\":10,\"k\":\"end\"}",
                                          "hashes.csv", "frame,ticks\n", NULL };
    write_zip(path, missing_media);
    TEST_ASSERT_NULL(replay_data_read(path, &err));
    TEST_ASSERT_NOT_NULL(strstr(err, "missing or damaged"));
    g_free(manifest);

    g_free(err);
    g_free(path);
}


/** @brief Text `manifest.json` z ZIPu záznamu (g_free). */
static char *read_manifest(const char *path)
{
    snapshot_io_t *io = snapshot_io_open_read(path);
    TEST_ASSERT_NOT_NULL(io);
    uint8_t *buf = NULL;
    size_t len = 0;
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_read_bin(io, "manifest.json", &buf, &len));
    snapshot_io_close(io);
    char *t = g_strndup((const char *)buf, len);
    g_free(buf);
    return t;
}


/** @brief Zapíše a přečte záznam s manifestem @p manifest a entry médií (jméno, obsah; NULL ukončuje). */
static st_REPLAY_DATA *read_with_manifest(const char *path, const char *manifest, const char *const *media, char **err)
{
    const char *e[16] = { "manifest.json", manifest, "start.mzs", "x", "inputs.jsonl", "{\"f\":10,\"k\":\"end\"}",
                          "hashes.csv", "frame,ticks\n", NULL };
    int n = 8;
    for (int i = 0; media && media[i] && n < 14; i++) e[n++] = media[i];
    e[n] = NULL;
    write_zip(path, e);
    g_free(*err);
    *err = NULL;
    return replay_data_read(path, err);
}


/*
 * Etapa 4 předvydávací revize: verze formátu podle ROM disku. Záznam
 * s položkou `romdisk` se zapíše jako verze 2, bez ní jako verze 1;
 * čtečka verzi 0 odmítne, verze 2 musí mít položku vloženou
 * a nejvýš 64 KiB (i prázdnou s otiskem prázdných dat), verze 1 ji mít
 * nesmí. Na `0f17cae85` se test nepřeloží (verze a slot neexistují).
 */
void test_romdisk_format_version(void)
{
    char *path = g_build_filename(s_tmpdir, "rd.mzr", NULL);
    char *err = NULL;
    uint8_t snap[16] = { 1, 2, 3 };

    /* zápis: bez položky verze 1, s položkou (i prázdnou) verze 2 */
    st_REPLAY_DATA *d = make_sample();
    d->start_snapshot = g_memdup2(snap, sizeof(snap));
    d->start_snapshot_size = sizeof(snap);
    TEST_ASSERT_TRUE_MESSAGE(replay_data_write(d, path, &err), err ? err : "");
    char *m = read_manifest(path);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(m, "\"version\" : 1,"), m);
    g_free(m);
    st_REPLAY_DATA *r = replay_data_read(path, &err);
    TEST_ASSERT_NOT_NULL_MESSAGE(r, err ? err : "");
    TEST_ASSERT_EQUAL_UINT32(REPLAY_FORMAT_VERSION_BASE, r->format_version);
    replay_data_free(r);

    uint8_t img[700];
    for (int i = 0; i < 700; i++) img[i] = (uint8_t)(i * 7 + 3);
    TEST_ASSERT_TRUE(replay_data_add_media(d, REPLAY_MEDIA_ROMDISK_SLOT, "rd.rom", img, sizeof(img), NULL, true) >= 0);
    TEST_ASSERT_TRUE_MESSAGE(replay_data_write(d, path, &err), err ? err : "");
    m = read_manifest(path);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(m, "\"version\" : 2,"), m);
    g_free(m);
    r = replay_data_read(path, &err);
    TEST_ASSERT_NOT_NULL_MESSAGE(r, err ? err : "");
    TEST_ASSERT_EQUAL_UINT32(REPLAY_FORMAT_VERSION_ROMDISK, r->format_version);
    const st_REPLAY_MEDIA *rm = replay_data_find_media(r, REPLAY_MEDIA_ROMDISK_SLOT);
    TEST_ASSERT_NOT_NULL(rm);
    TEST_ASSERT_EQUAL_UINT64(sizeof(img), rm->size);
    TEST_ASSERT_EQUAL_MEMORY(img, rm->data, sizeof(img));
    replay_data_free(r);

    TEST_ASSERT_TRUE(replay_data_add_media(d, REPLAY_MEDIA_ROMDISK_SLOT, "", (const uint8_t *)"", 0, NULL, true) >= 0);
    TEST_ASSERT_TRUE_MESSAGE(replay_data_write(d, path, &err), err ? err : "");
    r = replay_data_read(path, &err);
    TEST_ASSERT_NOT_NULL_MESSAGE(r, err ? err : "");
    TEST_ASSERT_EQUAL_UINT32(REPLAY_FORMAT_VERSION_ROMDISK, r->format_version);
    rm = replay_data_find_media(r, REPLAY_MEDIA_ROMDISK_SLOT);
    TEST_ASSERT_NOT_NULL(rm);
    TEST_ASSERT_NOT_NULL(rm->data);
    TEST_ASSERT_EQUAL_UINT64(0, rm->size);
    replay_data_free(r);
    replay_data_free(d);

    /* čtení: manifesty ručně */
    char sha3[REPLAY_HASH_HEX_LEN + 1];
    replay_sha256_hex((const uint8_t *)"abc", 3, sha3);
    char sha0[REPLAY_HASH_HEX_LEN + 1];
    replay_sha256_hex((const uint8_t *)"", 0, sha0);
    const char *const abc[] = { "media/romdisk.bin", "abc", NULL };

    char *man = g_strdup_printf("{\"format\":\"mz800emu-replay\",\"version\":2,\"media\":["
                                "{\"slot\":\"romdisk\",\"size\":3,\"sha256\":\"%s\",\"embedded\":true}]}", sha3);
    r = read_with_manifest(path, man, abc, &err);
    TEST_ASSERT_NOT_NULL_MESSAGE(r, err ? err : "");
    replay_data_free(r);
    g_free(man);

    /* verze 1 s položkou romdisk: odmítnout (starší čtečka by obraz přešla) */
    man = g_strdup_printf("{\"format\":\"mz800emu-replay\",\"version\":1,\"media\":["
                          "{\"slot\":\"romdisk\",\"size\":3,\"sha256\":\"%s\",\"embedded\":true}]}", sha3);
    TEST_ASSERT_NULL(read_with_manifest(path, man, abc, &err));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(err, "romdisk"), err);
    g_free(man);

    /* verze 2 bez položky */
    TEST_ASSERT_NULL(read_with_manifest(path, "{\"format\":\"mz800emu-replay\",\"version\":2,\"media\":[]}", NULL, &err));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(err, "romdisk"), err);
    TEST_ASSERT_NULL(read_with_manifest(path, "{\"format\":\"mz800emu-replay\",\"version\":2}", NULL, &err));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(err, "romdisk"), err);

    /* verze 2, položka jen s otiskem (nevložená) */
    man = g_strdup_printf("{\"format\":\"mz800emu-replay\",\"version\":2,\"media\":["
                          "{\"slot\":\"romdisk\",\"size\":3,\"sha256\":\"%s\",\"embedded\":false}]}", sha3);
    TEST_ASSERT_NULL(read_with_manifest(path, man, NULL, &err));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(err, "romdisk"), err);
    g_free(man);

    /* verze 2, položka nad 64 KiB */
    man = g_strdup_printf("{\"format\":\"mz800emu-replay\",\"version\":2,\"media\":["
                          "{\"slot\":\"romdisk\",\"size\":65537,\"sha256\":\"%s\",\"embedded\":true}]}", sha3);
    TEST_ASSERT_NULL(read_with_manifest(path, man, abc, &err));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(err, "romdisk"), err);
    g_free(man);

    /* verze 2, poškozený obsah a chybějící entry */
    man = g_strdup_printf("{\"format\":\"mz800emu-replay\",\"version\":2,\"media\":["
                          "{\"slot\":\"romdisk\",\"size\":3,\"sha256\":\"%s\",\"embedded\":true}]}", sha3);
    const char *const abd[] = { "media/romdisk.bin", "abd", NULL };
    TEST_ASSERT_NULL(read_with_manifest(path, man, abd, &err));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(err, "media/romdisk.bin"), err);
    TEST_ASSERT_NULL(read_with_manifest(path, man, NULL, &err));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(err, "media/romdisk.bin"), err);
    g_free(man);

    /* verze 2, prázdný obraz: otisk musí být otisk prázdných dat */
    man = g_strdup_printf("{\"format\":\"mz800emu-replay\",\"version\":2,\"media\":["
                          "{\"slot\":\"romdisk\",\"size\":0,\"sha256\":\"%s\",\"embedded\":true}]}", sha0);
    r = read_with_manifest(path, man, NULL, &err);
    TEST_ASSERT_NOT_NULL_MESSAGE(r, err ? err : "");
    replay_data_free(r);
    g_free(man);
    man = g_strdup_printf("{\"format\":\"mz800emu-replay\",\"version\":2,\"media\":["
                          "{\"slot\":\"romdisk\",\"size\":0,\"sha256\":\"%s\",\"embedded\":true}]}", sha3);
    TEST_ASSERT_NULL(read_with_manifest(path, man, NULL, &err));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(err, "romdisk"), err);
    g_free(man);

    /* verze 0 */
    TEST_ASSERT_NULL(read_with_manifest(path, "{\"format\":\"mz800emu-replay\",\"version\":0}", NULL, &err));
    TEST_ASSERT_NOT_NULL(strstr(err, "unsupported version"));

    g_free(err);
    g_free(path);
}


/**
 * @brief Zapíše záznam a ověří verzi v manifestu, po přečtení i `gide_connected`.
 * @param d       Záznam se startovním snapshotem.
 * @param path    Soubor (přepíše se).
 * @param version Očekávaná verze.
 */
static void check_written_version(const st_REPLAY_DATA *d, const char *path, unsigned version)
{
    char *err = NULL;
    TEST_ASSERT_TRUE_MESSAGE(replay_data_write(d, path, &err), err ? err : "");
    char *m = read_manifest(path);
    char *want = g_strdup_printf("\"version\" : %u,", version);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(m, want), m);
    g_free(want);
    g_free(m);
    st_REPLAY_DATA *r = replay_data_read(path, &err);
    TEST_ASSERT_NOT_NULL_MESSAGE(r, err ? err : "");
    TEST_ASSERT_EQUAL_UINT32(version, r->format_version);
    TEST_ASSERT_EQUAL_INT(version == REPLAY_FORMAT_VERSION_GIDE, r->gide_connected);
    replay_data_free(r);
    g_free(err);
}


/** @brief Verze 3: rozhoduje připojení karty GIDE, ne obraz disku ani ROM disk. */
void test_gide_version_written(void)
{
    char *path = g_build_filename(s_tmpdir, "gide.mzr", NULL);
    const uint8_t img[5] = { 9, 8, 7, 6, 5 };
    st_REPLAY_DATA *d = make_sample();
    d->start_snapshot = g_memdup2("abc", 3);
    d->start_snapshot_size = 3;
    d->media_known = true;
    TEST_ASSERT_EQUAL_INT(3, REPLAY_FORMAT_VERSION_GIDE);
    check_written_version(d, path, REPLAY_FORMAT_VERSION_BASE);
    d->gide_connected = true;
    check_written_version(d, path, REPLAY_FORMAT_VERSION_GIDE);
    TEST_ASSERT_TRUE(replay_data_add_media(d, "gide.1", "x.img", img, sizeof(img), NULL, true) >= 0);
    check_written_version(d, path, REPLAY_FORMAT_VERSION_GIDE);
    TEST_ASSERT_TRUE(replay_data_add_media(d, REPLAY_MEDIA_ROMDISK_SLOT, "rd.rom", img, sizeof(img), NULL, true) >= 0);
    check_written_version(d, path, REPLAY_FORMAT_VERSION_GIDE);
    replay_data_free(d);

    d = make_sample();
    d->start_snapshot = g_memdup2("abc", 3);
    d->start_snapshot_size = 3;
    TEST_ASSERT_TRUE(replay_data_add_media(d, REPLAY_MEDIA_ROMDISK_SLOT, "rd.rom", img, sizeof(img), NULL, true) >= 0);
    check_written_version(d, path, REPLAY_FORMAT_VERSION_ROMDISK);
    replay_data_free(d);
    g_free(path);
}


/** @brief Čtečka: kombinace verze a médií, které zápis nevytvoří, odmítne s důvodem. */
void test_gide_reader_rejects(void)
{
    char sha[REPLAY_HASH_HEX_LEN + 1];
    replay_sha256_hex((const uint8_t *)"abc", 3, sha);
    char *gide0 = g_strdup_printf("{\"slot\":\"gide.0\",\"size\":3,\"sha256\":\"%s\",\"embedded\":true}", sha);
    char *gide1 = g_strdup_printf("{\"slot\":\"gide.1\",\"size\":3,\"sha256\":\"%s\",\"embedded\":false}", sha);
    char *gide2 = g_strdup_printf("{\"slot\":\"gide.2\",\"size\":3,\"sha256\":\"%s\",\"embedded\":false}", sha);
    char *gide_x = g_strdup_printf("{\"slot\":\"gide.x\",\"size\":3,\"sha256\":\"%s\",\"embedded\":false}", sha);
    char *gide_01 = g_strdup_printf("{\"slot\":\"gide.01\",\"size\":3,\"sha256\":\"%s\",\"embedded\":false}", sha);
    char *gide_none = g_strdup_printf("{\"slot\":\"gide.\",\"size\":3,\"sha256\":\"%s\",\"embedded\":false}", sha);
    char *rd = g_strdup_printf("{\"slot\":\"romdisk\",\"size\":3,\"sha256\":\"%s\",\"embedded\":true}", sha);
    char *rd_hash = g_strdup_printf("{\"slot\":\"romdisk\",\"size\":3,\"sha256\":\"%s\",\"embedded\":false}", sha);
    char *rd_big = g_strdup_printf("{\"slot\":\"romdisk\",\"size\":65537,\"sha256\":\"%s\",\"embedded\":true}", sha);
    const struct
    {
        int version;       /**< Verze v manifestu. */
        const char *items; /**< Obsah pole médií, NULL = manifest pole nemá. */
        const char *item2; /**< Druhá položka, NULL = není. */
        const char *error; /**< Část textu chyby, NULL = záznam se načte. */
    } k[] = {
        { 1, gide0, NULL, "version 1 must not have the media item gide.0" },
        { 2, rd, gide1, "version 2 must not have the media item gide.1" },
        { 2, "", NULL, "version 2 needs the embedded media item romdisk" },
        { 3, rd_hash, NULL, "version 3 needs the embedded media item romdisk" },
        { 3, rd_big, NULL, "version 3 needs the embedded media item romdisk" },
        { 3, NULL, NULL, "version 3 needs the list of media" },
        { 3, gide0, gide2, "the media item gide.2 is not a GIDE disk (gide.0 or gide.1)" },
        { 3, gide_x, NULL, "the media item gide.x is not a GIDE disk (gide.0 or gide.1)" },
        { 3, gide_01, NULL, "the media item gide.01 is not a GIDE disk (gide.0 or gide.1)" },
        { 3, gide_none, NULL, "the media item gide. is not a GIDE disk (gide.0 or gide.1)" },
        { 1, gide2, NULL, "version 1 must not have the media item gide.2" },
        { 4, "", NULL, "unsupported version (this emulator reads versions 1 to 3)" },
        { 3, "", NULL, NULL },
        { 3, gide0, gide1, NULL },
        { 3, gide1, rd, NULL },
    };
    const char *const files[] = { "media/romdisk.bin", "abc", "media/gide.0.bin", "abc", NULL };
    char *path = g_build_filename(s_tmpdir, "gide-r.mzr", NULL);
    char *err = NULL;
    for (size_t i = 0; i < G_N_ELEMENTS(k); i++)
    {
        char *media = k[i].items ? g_strdup_printf(",\"media\":[%s%s%s]", k[i].items, k[i].item2 ? "," : "",
                                                   k[i].item2 ? k[i].item2 : "")
                                 : g_strdup("");
        char *man = g_strdup_printf("{\"format\":\"mz800emu-replay\",\"version\":%d%s}", k[i].version, media);
        st_REPLAY_DATA *r = read_with_manifest(path, man, files, &err);
        if (k[i].error)
        {
            TEST_ASSERT_NULL_MESSAGE(r, man);
            TEST_ASSERT_NOT_NULL_MESSAGE(strstr(err, k[i].error), err);
        }
        else
        {
            TEST_ASSERT_NOT_NULL_MESSAGE(r, err ? err : man);
            TEST_ASSERT_TRUE(r->gide_connected);
            replay_data_free(r);
        };
        g_free(man);
        g_free(media);
    };
    g_free(err);
    g_free(path);
    g_free(gide0);
    g_free(gide1);
    g_free(gide2);
    g_free(gide_x);
    g_free(gide_01);
    g_free(gide_none);
    g_free(rd);
    g_free(rd_hash);
    g_free(rd_big);
}


/* Starší záznam bez sloupce periph a bez nových polí manifestu se načte. */
void test_read_old_layout(void)
{
    char *path = g_build_filename(s_tmpdir, "old.mzr", NULL);
    char *err = NULL;
    char hex[REPLAY_HASH_HEX_LEN + 1];
    memset(hex, 'b', REPLAY_HASH_HEX_LEN);
    hex[REPLAY_HASH_HEX_LEN] = '\0';
    char *csv = g_strdup_printf("frame,ticks,cpu,ram,memext,vram,pcg\n0,5,%s,,,,\n", hex);
    const char *const old[] = { "manifest.json", "{\"format\":\"mz800emu-replay\",\"version\":1}",
                                "start.mzs", "x", "inputs.jsonl", "{\"f\":10,\"k\":\"end\"}",
                                "hashes.csv", csv, NULL };
    write_zip(path, old);
    st_REPLAY_DATA *r = replay_data_read(path, &err);
    TEST_ASSERT_NOT_NULL_MESSAGE(r, err ? err : "");
    TEST_ASSERT_EQUAL_UINT(1, r->hashes->len);
    st_REPLAY_HASH_ROW *h = &g_array_index(r->hashes, st_REPLAY_HASH_ROW, 0);
    TEST_ASSERT_EQUAL_STRING(hex, h->part[REPLAY_HASH_CPU]);
    TEST_ASSERT_EQUAL_STRING("", h->part[REPLAY_HASH_PERIPH]);
    TEST_ASSERT_FALSE(r->media_known);
    TEST_ASSERT_NULL(r->rtc_base);
    TEST_ASSERT_NULL(r->cmt_json);
    TEST_ASSERT_NULL(r->devbus_conflict);
    TEST_ASSERT_NULL(r->devbus_bus_idle);
    TEST_ASSERT_EQUAL_INT(REPLAY_JOY_TYPE_UNKNOWN, r->joy_type[0]);
    /* záznam před E7b-2: kabel 0, bez stavu sítě */
    TEST_ASSERT_EQUAL_INT(0, r->unicard_net_cable);
    TEST_ASSERT_NULL(r->unicard_net_state);
    replay_data_free(r);
    g_free(csv);
    g_free(err);
    g_free(path);
}


/* Událost sítě karty: data v base64 tam i zpět, druhy faktů, kontroly čtení. */
void test_unicard_net_events(void)
{
    st_REPLAY_DATA *d = replay_data_new();
    st_REPLAY_EVENT ev;
    memset(&ev, 0, sizeof(ev));
    ev.frame = 7;
    ev.at = REPLAY_AT_BOUNDARY;
    ev.kind = REPLAY_EV_UNICARD_NET;
    ev.net_fact = 0;    /* link */
    ev.net_value = 1;
    replay_data_add_event(d, &ev);
    const uint8_t bytes[] = { 0x00, 0xFF, 'h', 'i' };
    ev.frame = 8;
    ev.net_fact = 3;    /* data */
    ev.net_id = 5;
    ev.net_value = 0;
    ev.data = (uint8_t *)bytes;
    ev.data_len = sizeof(bytes);
    replay_data_add_event(d, &ev);
    ev.net_fact = 6;    /* dnsfail */
    ev.net_id = 2;
    ev.net_value = 3;
    ev.data = NULL;
    ev.data_len = 0;
    replay_data_add_event(d, &ev);
    d->frames = 9;
    TEST_ASSERT_FALSE(d->has_debugger_events);

    char *text = replay_data_inputs_to_jsonl(d);
    TEST_ASSERT_NOT_NULL(strstr(text, "\"k\":\"unicard_net\",\"e\":\"link\",\"c\":0,\"v\":1}"));
    TEST_ASSERT_NOT_NULL(strstr(text, "\"e\":\"data\",\"c\":5,\"v\":0,\"d\":\"AP9oaQ==\""));
    st_REPLAY_DATA *r = replay_data_new();
    char *err = NULL;
    TEST_ASSERT_TRUE_MESSAGE(replay_data_inputs_from_jsonl(r, text, &err), err ? err : "");
    TEST_ASSERT_EQUAL_UINT(3, r->events->len);
    TEST_ASSERT_FALSE(r->has_debugger_events);
    st_REPLAY_EVENT *e = &g_array_index(r->events, st_REPLAY_EVENT, 1);
    TEST_ASSERT_EQUAL_INT(REPLAY_EV_UNICARD_NET, e->kind);
    TEST_ASSERT_EQUAL_UINT32(3, e->net_fact);
    TEST_ASSERT_EQUAL_UINT32(5, e->net_id);
    TEST_ASSERT_EQUAL_UINT32(sizeof(bytes), e->data_len);
    TEST_ASSERT_EQUAL_MEMORY(bytes, e->data, sizeof(bytes));
    e = &g_array_index(r->events, st_REPLAY_EVENT, 2);
    TEST_ASSERT_EQUAL_UINT32(6, e->net_fact);
    TEST_ASSERT_EQUAL_UINT32(3, e->net_value);
    TEST_ASSERT_NULL(e->data);

    /* zkrácení záznamu uvolní data zahozených událostí (bez úniku, ASan/valgrind) */
    replay_data_truncate(r, 1, 0, 0);
    TEST_ASSERT_EQUAL_UINT(1, r->events->len);

    TEST_ASSERT_TRUE(inputs_fail_with("{\"f\":1,\"at\":\"b\",\"k\":\"unicard_net\",\"e\":\"x\",\"c\":1,\"v\":0}\n"
                                      "{\"f\":2,\"k\":\"end\"}\n", "unknown \"e\""));
    TEST_ASSERT_TRUE(inputs_fail_with("{\"f\":1,\"at\":\"b\",\"k\":\"unicard_net\",\"e\":\"data\",\"c\":1,\"v\":0}\n"
                                      "{\"f\":2,\"k\":\"end\"}\n", "missing \"d\""));
    TEST_ASSERT_TRUE(inputs_fail_with("{\"f\":1,\"at\":\"b\",\"k\":\"unicard_net\",\"e\":\"conn\",\"c\":1,\"v\":0,"
                                      "\"d\":\"AA==\"}\n{\"f\":2,\"k\":\"end\"}\n", "unexpected \"d\""));
    TEST_ASSERT_TRUE(inputs_fail_with("{\"f\":1,\"at\":\"b\",\"k\":\"unicard_net\",\"e\":\"link\",\"c\":3,\"v\":0}\n"
                                      "{\"f\":2,\"k\":\"end\"}\n", "invalid \"c\""));
    TEST_ASSERT_TRUE(inputs_fail_with("{\"f\":1,\"at\":\"b\",\"k\":\"unicard_net\",\"e\":\"conn\",\"c\":0,\"v\":0}\n"
                                      "{\"f\":2,\"k\":\"end\"}\n", "invalid \"c\""));

#ifdef MZ800EMU_TEST_HOOKS
    /* součet dat unicard_net nad stropem načtení (tady snížený na 6 B) soubor odmítne;
     * snížení z prostředí je jen v sestavení s háčky (MZ_TEST_HOOKS) */
    g_setenv("MZ800EMU_REPLAY_UNICARD_NET_LOAD_LIMIT", "6", TRUE);
    const char *two = "{\"f\":1,\"at\":\"b\",\"k\":\"unicard_net\",\"e\":\"data\",\"c\":1,\"v\":0,\"d\":\"YWJj\"}\n"
                      "{\"f\":1,\"at\":\"b\",\"k\":\"unicard_net\",\"e\":\"data\",\"c\":1,\"v\":0,\"d\":\"ZGVm\"}\n";
    char *over = g_strconcat(two, "{\"f\":1,\"at\":\"b\",\"k\":\"unicard_net\",\"e\":\"data\",\"c\":1,\"v\":0,"
                             "\"d\":\"Zw==\"}\n{\"f\":2,\"k\":\"end\"}\n", NULL);
    TEST_ASSERT_TRUE(inputs_fail_with(over, "line 3: Unicard network data exceed the limit of 6 bytes"));
    char *at = g_strconcat(two, "{\"f\":2,\"k\":\"end\"}\n", NULL);
    st_REPLAY_DATA *lim = replay_data_new();
    char *lerr = NULL;
    TEST_ASSERT_TRUE_MESSAGE(replay_data_inputs_from_jsonl(lim, at, &lerr), lerr ? lerr : "");
    TEST_ASSERT_EQUAL_UINT(2, lim->events->len);
    g_unsetenv("MZ800EMU_REPLAY_UNICARD_NET_LOAD_LIMIT");
    g_free(lerr);
    replay_data_free(lim);
    g_free(at);
#endif
    g_free(over);

    g_free(err);
    g_free(text);
    replay_data_free(r);
    replay_data_free(d);
}


/* Stav sítě karty v manifestu: kabel a blob stavu tam i zpět. */
void test_unicard_net_manifest(void)
{
    st_REPLAY_DATA *d = make_sample();
    uint8_t snap[4] = { 9, 8, 7, 6 };
    d->start_snapshot = g_memdup2(snap, sizeof(snap));
    d->start_snapshot_size = sizeof(snap);
    d->unicard_net_cable = 1;
    uint8_t blob[5] = { 0x55, 1, 0, 0xAB, 0xCD };
    d->unicard_net_state = g_memdup2(blob, sizeof(blob));
    d->unicard_net_state_size = sizeof(blob);
    char *path = g_build_filename(s_tmpdir, "n.mzr", NULL);
    char *err = NULL;
    TEST_ASSERT_TRUE_MESSAGE(replay_data_write(d, path, &err), err ? err : "");
    st_REPLAY_DATA *r = replay_data_read(path, &err);
    TEST_ASSERT_NOT_NULL_MESSAGE(r, err ? err : "");
    TEST_ASSERT_EQUAL_INT(1, r->unicard_net_cable);
    TEST_ASSERT_EQUAL_UINT(sizeof(blob), r->unicard_net_state_size);
    TEST_ASSERT_EQUAL_MEMORY(blob, r->unicard_net_state, sizeof(blob));
    replay_data_free(r);
    replay_data_free(d);
    g_free(err);
    g_free(path);
}


int main(int argc, char **argv)
{
    mztest_parse_args(argc, argv);
    mztest_init();

    UNITY_BEGIN();
    RUN_TEST(test_inputs_roundtrip);
    RUN_TEST(test_inputs_rejects_invalid);
    RUN_TEST(test_inputs_tolerates_blank_lines);
    RUN_TEST(test_file_roundtrip);
    RUN_TEST(test_write_replaces_target);
    RUN_TEST(test_write_requires_snapshot);
    RUN_TEST(test_read_rejects_foreign);
    RUN_TEST(test_file_media_roundtrip);
    RUN_TEST(test_media_slots);
    RUN_TEST(test_read_old_layout);
    RUN_TEST(test_romdisk_format_version);
    RUN_TEST(test_gide_version_written);
    RUN_TEST(test_gide_reader_rejects);
    RUN_TEST(test_unicard_net_events);
    RUN_TEST(test_unicard_net_manifest);
    int result = UNITY_END();
    mztest_teardown();
    return result;
}
