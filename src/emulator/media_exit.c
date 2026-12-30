/**
 * @file   media_exit.c
 * @brief  Příprava ukončení: poslední pokus o uložení obrazů FDD a Quick Disku.
 *
 * Kontrakt v media_exit.h.
 */

#include "media_exit.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>

#include <glib.h>
#include <glib/gstdio.h>

#ifdef _WIN32
#include <io.h>         /* _commit(), _write(), _close() */
/** @brief Synchronizace obsahu souboru s úložištěm (Windows: FlushFileBuffers()). */
#define MEDIA_EXIT_FSYNC(fd) _commit(fd)
#else
#include <unistd.h>     /* fsync(), write(), close() */
/** @brief Synchronizace obsahu souboru s úložištěm (POSIX). */
#define MEDIA_EXIT_FSYNC(fd) fsync(fd)
#endif
#ifndef O_BINARY
/** @brief Na POSIX binární režim neexistuje. */
#define O_BINARY 0
#endif

#include "mzarch/mzarch_config.h"
#include "emulator.h"
#include "replay.h"
#include "device_request.h"
#include "libs/generic_driver/generic_driver.h"
#if CFG_HWEXT_HAVE_FDC
#include "hw-generic/fdc/fdc.h"
#endif
#if CFG_HWEXT_HAVE_QDISK
#include "hw-generic/qdisk/qdisk.h"
#endif
#if CFG_HWEXT_HAVE_RAMDISK
#include "hw-generic/ramdisk/ramdisk.h"
#if MZARCH == 800
#include "hw-generic/ramdisk/rrd.h"
#endif
#endif
#if CFG_HWEXT_HAVE_ROMDISK
#include "hw-generic/romdisk/romdisk.h"
#endif
#include "hw-generic/cmt/cmt.h"
#include "hw-generic/fdc/fdc_fileid.h"
#if CFG_HWEXT_HAVE_IDE8
#include "hw-generic/ide8/ide8.h"
#endif
#if CFG_HWEXT_HAVE_GIDE
#include "hw-generic/gide/gide.h"
#endif
#include "hw-generic/printer/printer.h"
#include "hw-generic/unicard/unicard.h"
#include "hw-generic/psg/psg.h"
#include "audio_capture.h"
#include "libs/sdlapp/sdlapp_paths.h"
#include "main.h" /* g_sdlapp (cesty vůči konfiguračnímu adresáři) */
#include "libs/sdlapp/sdlapp.h"


/** @brief Zámek výsledku a konečného rozhodnutí (statický GMutex nepotřebuje init). */
static GMutex s_lock;
/** @brief Poslední výsledek přípravy z media_exit_request() (pod s_lock). */
static st_MEDIA_EXIT_REPORT s_report;
/** @brief true = s_report čeká na vyzvednutí (pod s_lock). */
static bool s_report_ready = false;
/**
 * @brief Konečné rozhodnutí: média (druh, číslo) a generace vložení, které
 *        dialog ukázal a uživatel zvolil konec bez uložení (pod s_lock).
 *
 * Nulová struktura = žádné rozhodnutí (media_exit_clear_final()).
 */
static st_MEDIA_UNSAVED_ALLOW s_final;
/**
 * @brief Pauza přípravy z UI (jen emu vlákno, funkce zásahů fronty).
 *
 * `held` = od posledního zrušení proběhl aspoň jeden media_exit_request();
 * `ours` = emulace při prvním z nich běžela a pozastavil ji on (zrušení ji
 * rozběhne). Invariant: `ours` implikuje `held`.
 */
static struct {
    bool held;  /**< Požadavek z UI drží pauzu (do media_exit_cancel()). */
    bool ours;  /**< Pauzu způsobil požadavek (před ním emulace běžela). */
} s_pause;
/**
 * @brief Čítač zápisů do obrazu (`memspec.change_count`) u médií z konečného rozhodnutí (pod s_lock).
 *
 * Platí jen pro média s bitem v `s_final.mask`; zápis po přípravě (jiná
 * hodnota) rozhodnutí pro médium ruší.
 */
static uint32_t s_final_changes[MEDIA_UNSAVED_KIND_COUNT][MEDIA_UNSAVED_INDEX_COUNT];
/**
 * @brief Cíl úspěšného "Save as" v probíhajícím ukončení (kontrola kolize dalších "Save as").
 *
 * @invariant `used` = platný záznam; `id` vlastní záznam (fdc_fileid_clear()
 *            při zapomenutí); pro jedno médium nejvýš jeden záznam (nový
 *            cíl téhož média nahradí starý).
 */
typedef struct st_MEDIA_EXIT_SAVED_TO {
    bool                  used;   /**< Platný záznam. */
    en_MEDIA_UNSAVED_KIND kind;   /**< Médium, jehož obraz v cíli je. */
    int                   index;  /**< Číslo média. */
    st_FDC_FILEID         id;     /**< Identita cílového souboru po uložení. */
} st_MEDIA_EXIT_SAVED_TO;
/** @brief Cíle úspěšných "Save as" do media_exit_cancel() (pod s_lock). */
static st_MEDIA_EXIT_SAVED_TO s_saved_to[MEDIA_EXIT_ITEMS_MAX];
#ifdef MZTEST_HEADLESS
/** @brief [test] Vložená chyba zápisu "Save as" (media_exit_test_save_as_fault()). */
static en_MEDIA_EXIT_TEST_SAVE_AS_FAULT s_test_save_as_fault = MEDIA_EXIT_TEST_SAVE_AS_FAULT_NONE;
#endif
/** @brief Poslední výsledek "Save as..." z media_exit_request_save_as() (pod s_lock). */
static st_MEDIA_EXIT_SAVE_AS s_save_as;
/** @brief true = s_save_as čeká na vyzvednutí (pod s_lock). */
static bool s_save_as_ready = false;


const char *media_exit_data_name(en_MEDIA_EXIT_DATA d)
{
    switch (d) {
        case MEDIA_EXIT_DATA_RESCUED: return "rescued";
        case MEDIA_EXIT_DATA_OLDER_COPY: return "older_copy";
        case MEDIA_EXIT_DATA_LOST: return "lost";
    }
    return "unknown";
}


/**
 * @brief Obsahuje soubor @p path přesně obraz @p h v paměti?
 *
 * @param path Soubor kopie (UTF-8).
 * @param h    Handler média.
 * @return true = paměťový handler a soubor má stejnou délku i bajty.
 */
static bool media_exit_copy_matches(const char *path, const st_HANDLER *h)
{
    if (!path || !h || h->type != HANDLER_TYPE_MEMORY || !h->spec.memspec.ptr) return false;
    gchar *data = NULL;
    gsize len = 0;
    if (!g_file_get_contents(path, &data, &len, NULL)) return false;
    const bool same = (len == (gsize) h->spec.memspec.size)
                      && (memcmp(data, h->spec.memspec.ptr, len) == 0);
    g_free(data);
    return same;
}


/**
 * @brief Čítač zápisů do obrazu média (`memspec.change_count`).
 *
 * @param kind  Médium.
 * @param index Číslo média.
 * @return Hodnota čítače; 0 bez obrazu v paměti nebo u neznámého média.
 * @pre Zámek stavu zařízení drží volající (čte stav médií).
 */
static uint32_t media_exit_changes(en_MEDIA_UNSAVED_KIND kind, int index)
{
#if MZARCH == 800
    if (kind == MEDIA_UNSAVED_KIND_RRD && index == 0) return rrd_change_count();
#endif
#if CFG_HWEXT_HAVE_FDC
    if (kind == MEDIA_UNSAVED_KIND_FDD && index >= 0 && index < FDC_INSTANCE_COUNT * FDC_NUM_DRIVES) {
        const st_FDDrive *drv = &g_fdc[index / FDC_NUM_DRIVES].drive[index % FDC_NUM_DRIVES];
        if (drv->handler_valid && drv->handler.type == HANDLER_TYPE_MEMORY)
            return drv->handler.spec.memspec.change_count;
    }
#endif
#if CFG_HWEXT_HAVE_QDISK
    if (kind == MEDIA_UNSAVED_KIND_QD && index == 0 && g_qdisk.handler_valid
        && g_qdisk.handler.type == HANDLER_TYPE_MEMORY)
        return g_qdisk.handler.spec.memspec.change_count;
#endif
    (void) kind;
    (void) index;
    return 0;
}


/**
 * @brief Přidá neuložené médium do výsledku.
 *
 * Soubor a důvod vezme z posledního selhání uložení (media_unsaved_last()),
 * když patří témuž médiu; jinak použije @p path a obecný důvod. Stav dat
 * určí porovnání kopie @p rescue s obrazem v paměti.
 *
 * @param out    Výsledek (počet se zvýší, je-li místo).
 * @param kind   Médium.
 * @param index  Číslo média.
 * @param path   Soubor média (NULL = "").
 * @param h      Handler média (kvůli porovnání s kopií).
 * @param rescue Obnovovací kopie média (NULL = žádná).
 * @param reason Důvod, když chybí záznam selhání (NULL = obecný).
 */
static void media_exit_add(st_MEDIA_EXIT_REPORT *out, en_MEDIA_UNSAVED_KIND kind, int index, const char *path,
                           const st_HANDLER *h, const char *rescue, const char *reason)
{
    if (out->count >= MEDIA_EXIT_ITEMS_MAX) return;
    st_MEDIA_EXIT_ITEM *it = &out->item[out->count++];
    memset(it, 0, sizeof(*it));
    it->kind = kind;
    it->index = index;
    it->generation = media_unsaved_generation(kind, index);
    it->changes = media_exit_changes(kind, index);
    st_MEDIA_UNSAVED_ERROR e;
    if (!reason && media_unsaved_last(&e) && e.kind == kind && e.index == index) {
        g_strlcpy(it->path, e.path[0] ? e.path : (path ? path : ""), sizeof(it->path));
        g_strlcpy(it->reason, e.reason, sizeof(it->reason));
        it->file_changed = e.file_changed;
    } else {
        g_strlcpy(it->path, path ? path : "", sizeof(it->path));
        g_strlcpy(it->reason, reason ? reason : "the changes could not be saved", sizeof(it->reason));
    }
    if (rescue && rescue[0]) {
        g_strlcpy(it->rescue, rescue, sizeof(it->rescue));
        it->data = media_exit_copy_matches(rescue, h) ? MEDIA_EXIT_DATA_RESCUED : MEDIA_EXIT_DATA_OLDER_COPY;
    } else {
        it->data = MEDIA_EXIT_DATA_LOST;
    }
}


/**
 * @brief Platí konečné rozhodnutí pro médium v jeho dnešním vložení?
 *
 * @param kind  Médium.
 * @param index Číslo média.
 * @return true = médium je v konečném rozhodnutí (media_exit_set_final()),
 *         jeho generace (media_unsaved_generation()) se od dialogu nezměnila
 *         a od přípravy se do obrazu nezapsalo (čítač `memspec.change_count`).
 * @pre Zámek stavu zařízení drží volající.
 */
static bool media_exit_final_covers(en_MEDIA_UNSAVED_KIND kind, int index)
{
    if (kind <= MEDIA_UNSAVED_KIND_NONE || kind >= MEDIA_UNSAVED_KIND_COUNT) return false;
    if (index < 0 || index >= MEDIA_UNSAVED_INDEX_COUNT) return false;
    g_mutex_lock(&s_lock);
    const bool listed = (s_final.mask[kind] >> index) & 1u;
    const uint32_t gen = s_final.gen[kind][index];
    const uint32_t changes = s_final_changes[kind][index];
    g_mutex_unlock(&s_lock);
    return listed && gen == media_unsaved_generation(kind, index) && changes == media_exit_changes(kind, index);
}


/**
 * @brief Přidá médium vynechané podle konečného rozhodnutí (položka `discarded`).
 *
 * @param out    Výsledek.
 * @param kind   Médium.
 * @param index  Číslo média.
 * @param path   Soubor média.
 * @param h      Handler média (porovnání s kopií).
 * @param rescue Obnovovací kopie (NULL = žádná).
 */
static void media_exit_add_discarded(st_MEDIA_EXIT_REPORT *out, en_MEDIA_UNSAVED_KIND kind, int index,
                                     const char *path, const st_HANDLER *h, const char *rescue)
{
    const int before = out->count;
    media_exit_add(out, kind, index, path, h, rescue, "not saved: quit without saving was chosen");
    if (out->count > before) {
        out->item[out->count - 1].discarded = true;
        out->discarded++;
    }
}


/**
 * @brief Projde FDD a Quick Disk a média se změnami zkusí uložit.
 *
 * @param out       Výsledek (vynuluje se).
 * @param use_final true = médium z konečného rozhodnutí v témže vložení
 *                  neukládat, jen zapsat jako `discarded` (media_exit_at_exit());
 *                  false = ukládat vše (media_exit_prepare()).
 */
static void media_exit_scan(st_MEDIA_EXIT_REPORT *out, bool use_final)
{
    memset(out, 0, sizeof(*out));
    out->status = MEDIA_EXIT_STATUS_DONE;
    const bool took_lock = !device_state_lock_held();
    if (took_lock) device_state_lock();

#if CFG_HWEXT_HAVE_FDC
    for (unsigned f = 0; f < FDC_INSTANCE_COUNT; f++) {
        for (unsigned n = 0; n < FDC_NUM_DRIVES; n++) {
            st_FDC *fdc = &g_fdc[f];
            st_FDDrive *drv = &fdc->drive[n];
            if (!drv->handler_valid) continue;
            const int no = FDC_GLOBAL_DRIVE_NO(f, n);
            const int dirty = fdc_drive_has_unsaved_changes(fdc, n);
            if (dirty && use_final && media_exit_final_covers(MEDIA_UNSAVED_KIND_FDD, no)) {
                media_exit_add_discarded(out, MEDIA_UNSAVED_KIND_FDD, no, drv->filename, &drv->handler,
                                         fdc_drive_rescue_path(fdc, n));
                continue;
            }
            /* CACHED se změnami, DIRECT (fflush); DISCARD, ochrana a obraz
             * záznamu nic neukládají (fdc_sync_drive()) */
            if (!dirty && drv->handler.type == HANDLER_TYPE_MEMORY) continue;
            media_unsaved_note_clear();
            if (fdc_sync_drive(fdc, n)) {
                if (dirty) out->saved++;
                continue;
            }
            media_exit_add(out, MEDIA_UNSAVED_KIND_FDD, no, drv->filename, &drv->handler,
                           fdc_drive_rescue_path(fdc, n), NULL);
        }
    }
#endif

#if CFG_HWEXT_HAVE_QDISK
    if (g_qdisk.handler_valid) {
        const int dirty = qdisk_drive_has_unsaved_changes();
        if (dirty && use_final && media_exit_final_covers(MEDIA_UNSAVED_KIND_QD, 0)) {
            media_exit_add_discarded(out, MEDIA_UNSAVED_KIND_QD, 0, g_qdisk.filename, &g_qdisk.handler,
                                     qdisk_rescue_path());
        } else if (dirty || g_qdisk.handler.type != HANDLER_TYPE_MEMORY) {
            media_unsaved_note_clear();
            if (qdisk_sync_drive()) {
                if (dirty) out->saved++;
            } else {
                media_exit_add(out, MEDIA_UNSAVED_KIND_QD, 0, g_qdisk.filename, &g_qdisk.handler,
                               qdisk_rescue_path(), NULL);
            }
        }
    }
#endif

#if MZARCH == 800
    if (rrd_has_unsaved()) {
        st_HANDLER h = {0};
        h.type = HANDLER_TYPE_MEMORY;
        h.spec.memspec.ptr = g_rrd.image;
        h.spec.memspec.size = RRD_IMAGE_SIZE;
        if (use_final && media_exit_final_covers(MEDIA_UNSAVED_KIND_RRD, 0)) {
            media_exit_add_discarded(out, MEDIA_UNSAVED_KIND_RRD, 0, rrd_path(), &h, rrd_rescue_path());
        } else {
            media_unsaved_note_clear();
            if (rrd_flush()) out->saved++;
            else media_exit_add(out, MEDIA_UNSAVED_KIND_RRD, 0, rrd_path(), &h, rrd_rescue_path(), NULL);
        }
    }
#endif
    if (took_lock) device_state_unlock();
}


int media_exit_prepare(st_MEDIA_EXIT_REPORT *out)
{
    media_exit_scan(out, false);
    return out->count;
}


int media_exit_at_exit(st_MEDIA_EXIT_REPORT *out)
{
    media_exit_scan(out, true);
    media_exit_print(out);
    return out->count - out->discarded;
}


void media_exit_print(const st_MEDIA_EXIT_REPORT *r)
{
    if (!r) return;
    for (int i = 0; i < r->count; i++) {
        const st_MEDIA_EXIT_ITEM *it = &r->item[i];
        char name[32];
        media_unsaved_kind_name(it->kind, it->index, name, sizeof(name));
        fprintf(stderr, "[EXIT] %s: the changes to '%s' were not saved: %s\n", name, it->path, it->reason);
        switch (it->data) {
            case MEDIA_EXIT_DATA_RESCUED:
                fprintf(stderr, "[EXIT] %s: the complete current image was saved to '%s'%s\n", name, it->rescue,
                        it->discarded ? "" : "; open this file next time");
                break;
            case MEDIA_EXIT_DATA_OLDER_COPY:
                fprintf(stderr, "[EXIT] %s: the new data cannot be saved and is lost; an older copy from an earlier "
                                "failed save is in '%s'\n", name, it->rescue);
                break;
            case MEDIA_EXIT_DATA_LOST:
            default:
                fprintf(stderr, "[EXIT] %s: the new data cannot be saved and is lost (no copy could be written)\n", name);
                break;
        }
    }
}


/**
 * @brief Funkce zásahu media_exit_request(): pauza, příprava a uložení výsledku pro UI.
 *
 * Při přehrávání záznamu nic neuloží ani nepozastaví a výsledek označí
 * MEDIA_EXIT_STATUS_REJECTED_REPLAY. Jinak první požadavek od zrušení
 * pozastaví běžící emulaci (s_pause), pak media_exit_prepare().
 *
 * @param a Nepoužito.
 * @return Počet neuložených médií (výsledek zásahu `rc`); -1 = odmítnuto
 *         kvůli přehrávání.
 * @pre Emu vlákno v device_request_poll() (zámek stavu zařízení drží poll).
 */
static int media_exit_request_exec(const st_DEVICE_REQ_ARGS *a)
{
    (void) a;
    st_MEDIA_EXIT_REPORT *r = g_new0(st_MEDIA_EXIT_REPORT, 1);
    int rc;
    if (g_atomic_int_get(&g_replay_mode) == REPLAY_MODE_PLAYING) {
        r->status = MEDIA_EXIT_STATUS_REJECTED_REPLAY;
        fprintf(stderr, "[EXIT] the exit preparation was refused: a recording is being played back; "
                        "stop the playback first\n");
        rc = -1;
    } else {
        if (!s_pause.held) {
            s_pause.held = true;
            s_pause.ours = !EMULATOR_TEST_PAUSED;
            if (s_pause.ours) {
                /* jako pauza z UI nebo MCP (DBGAPI_CMD_PAUSE) */
                g_emulator.pause_reason = EMU_PAUSE_REASON_MANUAL;
                emulator_pause(true);
            }
        }
        rc = media_exit_prepare(r);
    }
    r->seq = device_request_current_seq();
    g_mutex_lock(&s_lock);
    s_report = *r;
    s_report_ready = true;
    g_mutex_unlock(&s_lock);
    g_free(r);
    return rc;
}


uint32_t media_exit_request(void)
{
    return device_request_submit_host("media_exit_prepare", media_exit_request_exec, NULL);
}


uint32_t media_exit_request_overwrite(en_MEDIA_UNSAVED_KIND kind, int index, uint32_t generation)
{
    st_MEDIA_UNSAVED_ALLOW allow;
    memset(&allow, 0, sizeof(allow));
    media_unsaved_allow_add(&allow, kind, index, generation);
    return device_request_submit_host_overwrite("media_exit_prepare", media_exit_request_exec, &allow);
}


/** @brief Zapomene cíle úspěšných "Save as" (zrušení ukončení). @note Libovolné vlákno. */
static void media_exit_saved_to_forget(void)
{
    g_mutex_lock(&s_lock);
    for (int i = 0; i < MEDIA_EXIT_ITEMS_MAX; i++) {
        if (s_saved_to[i].used) fdc_fileid_clear(&s_saved_to[i].id);
        memset(&s_saved_to[i], 0, sizeof(s_saved_to[i]));
    }
    g_mutex_unlock(&s_lock);
}


/**
 * @brief Funkce zásahu media_exit_cancel(): vrátí pauzu z doby před prvním požadavkem.
 *
 * Zapomene i cíle úspěšných "Save as" (media_exit_saved_to_forget()); jako
 * zásah fronty proběhne po dříve zařazeném "Save as", takže pozdní výsledek
 * zrušeného ukončení v seznamu nezůstane.
 *
 * Rozběhne emulaci, jen když ji pozastavil media_exit_request_exec() a stále
 * stojí; stála-li už předtím, nechá ji stát.
 *
 * @param a Nepoužito.
 * @return 1 = emulace rozběhnuta, 0 = beze změny.
 * @pre Emu vlákno v device_request_poll().
 */
static int media_exit_cancel_exec(const st_DEVICE_REQ_ARGS *a)
{
    (void) a;
    media_exit_saved_to_forget();
    const bool resume = s_pause.held && s_pause.ours && EMULATOR_TEST_PAUSED;
    s_pause.held = false;
    s_pause.ours = false;
    if (resume) emulator_pause(false);
    return resume ? 1 : 0;
}


uint32_t media_exit_cancel(void)
{
    media_exit_clear_final();
    return device_request_submit_host("media_exit_cancel", media_exit_cancel_exec, NULL);
}


bool media_exit_take_report(st_MEDIA_EXIT_REPORT *out)
{
    g_mutex_lock(&s_lock);
    const bool got = s_report_ready;
    if (got) {
        *out = s_report;
        s_report_ready = false;
    }
    g_mutex_unlock(&s_lock);
    return got;
}


void media_exit_set_final(const st_MEDIA_EXIT_REPORT *r)
{
    st_MEDIA_UNSAVED_ALLOW f;
    memset(&f, 0, sizeof(f));
    uint32_t changes[MEDIA_UNSAVED_KIND_COUNT][MEDIA_UNSAVED_INDEX_COUNT];
    memset(changes, 0, sizeof(changes));
    for (int i = 0; r && i < r->count && i < MEDIA_EXIT_ITEMS_MAX; i++) {
        const st_MEDIA_EXIT_ITEM *it = &r->item[i];
        media_unsaved_allow_add(&f, it->kind, it->index, it->generation);
        if (it->kind > MEDIA_UNSAVED_KIND_NONE && it->kind < MEDIA_UNSAVED_KIND_COUNT && it->index >= 0
            && it->index < MEDIA_UNSAVED_INDEX_COUNT)
            changes[it->kind][it->index] = it->changes;
    }
    g_mutex_lock(&s_lock);
    s_final = f;
    memcpy(s_final_changes, changes, sizeof(s_final_changes));
    g_mutex_unlock(&s_lock);
}


void media_exit_clear_final(void)
{
    media_exit_set_final(NULL);
}


bool media_exit_is_final(void)
{
    g_mutex_lock(&s_lock);
    const bool any = media_unsaved_allow_any(&s_final);
    g_mutex_unlock(&s_lock);
    return any;
}


bool media_exit_has_unsaved(void)
{
    bool dirty = false;
    const bool took_lock = !device_state_lock_held();
    if (took_lock) device_state_lock();
#if CFG_HWEXT_HAVE_FDC
    for (unsigned f = 0; f < FDC_INSTANCE_COUNT && !dirty; f++)
        for (unsigned n = 0; n < FDC_NUM_DRIVES && !dirty; n++)
            if (g_fdc[f].drive[n].handler_valid && fdc_drive_has_unsaved_changes(&g_fdc[f], n)) dirty = true;
#endif
#if CFG_HWEXT_HAVE_QDISK
    if (!dirty && g_qdisk.handler_valid && qdisk_drive_has_unsaved_changes()) dirty = true;
#endif
#if MZARCH == 800
    if (rrd_has_unsaved()) dirty = true;
#endif
    if (took_lock) device_state_unlock();
    return dirty;
}


/**
 * @brief Je soubor @p path totožný se souborem s identitou @p target?
 *
 * @param target Identita cíle.
 * @param path   Porovnávaný soubor (NULL nebo "" = ne).
 * @return true = tentýž soubor (fdc_fileid_same(): klíč cesty nebo číslo souboru).
 * @note Sahá na souborový systém (zjištění identity @p path).
 */
static bool media_exit_same_path(const st_FDC_FILEID *target, const char *path)
{
    if (!path || !path[0]) return false;
    st_FDC_FILEID id;
    memset(&id, 0, sizeof(id));
    fdc_fileid_init(&id, path);
    const bool same = fdc_fileid_same(&id, target);
    fdc_fileid_clear(&id);
    return same;
}


/**
 * @brief Normalizovaná absolutní cesta pro porovnání předpony (oddělovač `/`, na Windows bez rozlišení velikosti).
 *
 * @param path Cesta (UTF-8; relativní vůči aktuálnímu adresáři procesu).
 * @return Nový řetězec (g_free) bez koncového oddělovače, NULL pro prázdnou cestu.
 */
static gchar *media_exit_path_key(const char *path)
{
    if (!path || !path[0]) return NULL;
    gchar *abs = g_canonicalize_filename(path, NULL);
    for (gchar *c = abs; *c; c++)
        if (*c == '\\') *c = '/';
    size_t l = strlen(abs);
    while (l > 1 && abs[l - 1] == '/') abs[--l] = 0;
#ifdef _WIN32
    gchar *folded = g_utf8_casefold(abs, -1);
    g_free(abs);
    return folded;
#else
    return abs;
#endif
}


/**
 * @brief Leží cíl uvnitř adresáře @p dir (i ve vnořeném podadresáři)?
 *
 * @param path Cíl (UTF-8).
 * @param dir  Adresář (UTF-8), NULL nebo "" = ne.
 * @return true = cesta cíle začíná cestou adresáře a oddělovačem (porovnání
 *         řetězců po g_canonicalize_filename(); odkazy a zkratky jmen se
 *         neřeší).
 */
static bool media_exit_path_inside(const char *path, const char *dir)
{
    gchar *p = media_exit_path_key(path);
    gchar *d = media_exit_path_key(dir);
    bool inside = false;
    if (p && d) {
        const size_t dl = strlen(d);
        inside = (strncmp(p, d, dl) == 0) && (p[dl] == '/' || (dl > 0 && d[dl - 1] == '/'));
    }
    g_free(p);
    g_free(d);
    return inside;
}


/**
 * @brief Leží cíl v adresáři @p dir podle identity adresářů (rc-save2 F4)?
 *
 * Projde rodičovské adresáře cíle (od nejbližšího ke kořeni, lexikálně
 * podle g_canonicalize_filename()) a každý porovná s @p dir podle identity
 * adresáře (fdc_fileid_init_dir(): svazek a číslo, jinak klíč cesty).
 * Pozná tak kořen i pod jiným zápisem cesty (zkrácené jméno 8.3, jiná
 * velikost písmen na jiném svazku), přes spojení (junction) nebo
 * symbolický odkaz na adresář, kde porovnání předpony cesty
 * (media_exit_path_inside()) selže. Neexistující rodiče se přeskočí.
 *
 * @param path Cíl (UTF-8).
 * @param dir  Adresář (UTF-8), NULL nebo "" = ne.
 * @return true = některý rodič cíle je týž adresář jako @p dir.
 * @note Sahá na souborový systém (jedno otevření za každého rodiče).
 */
static bool media_exit_path_inside_by_id(const char *path, const char *dir)
{
    if (!path || !path[0] || !dir || !dir[0]) return false;
    st_FDC_FILEID root;
    memset(&root, 0, sizeof(root));
    fdc_fileid_init_dir(&root, dir);
    bool inside = false;
    gchar *abs = g_canonicalize_filename(path, NULL);
    gchar *cur = g_path_get_dirname(abs);
    for (;;) {
        if (g_file_test(cur, G_FILE_TEST_IS_DIR)) {
            st_FDC_FILEID id;
            memset(&id, 0, sizeof(id));
            fdc_fileid_init_dir(&id, cur);
            inside = fdc_fileid_same(&id, &root);
            fdc_fileid_clear(&id);
            if (inside) break;
        }
        gchar *up = g_path_get_dirname(cur);
        const bool top = (strcmp(up, cur) == 0);
        g_free(cur);
        cur = up;
        if (top) break;
    }
    g_free(cur);
    g_free(abs);
    fdc_fileid_clear(&root);
    return inside;
}


/**
 * @brief Je cíl souborem, do kterého emulátor zapisuje mimo média (rc-save2 F4)?
 *
 * Zachycení zvuku (audio_capture_dup_output_paths(): CSV, WAV i capture.json,
 * který vznikne při konci zachycení) a záznam zápisů PSG
 * (psg_write_log_dup_path()). Přepis takového souboru obrazem média by
 * emulátor vzápětí přepsal nebo doplnil (a obraz poškodil).
 *
 * @param target Identita cíle.
 * @return Anglický důvod odmítnutí, nebo NULL.
 */
static const char *media_exit_output_collision(const st_FDC_FILEID *target)
{
    const char *why = NULL;
    char **ac = audio_capture_dup_output_paths();
    for (char **p = ac; p && *p && !why; p++)
        if (media_exit_same_path(target, *p)) why = "the file is an output file of the running audio capture";
    g_strfreev(ac);
    if (!why) {
        char *log = psg_write_log_dup_path();
        if (media_exit_same_path(target, log)) why = "the file is the PSG write log of the emulator";
        g_free(log);
    }
    return why;
}


/**
 * @brief Koliduje cíl s cílem dřívějšího úspěšného "Save as" jiného média v témže ukončení?
 *
 * @param target Identita cíle.
 * @param kind   Ukládané médium.
 * @param index  Číslo ukládaného média.
 * @return true = tentýž soubor už drží obraz jiného média (zápis by ho přepsal).
 */
static bool media_exit_saved_to_other(const st_FDC_FILEID *target, en_MEDIA_UNSAVED_KIND kind, int index)
{
    bool hit = false;
    g_mutex_lock(&s_lock);
    for (int i = 0; i < MEDIA_EXIT_ITEMS_MAX && !hit; i++) {
        const st_MEDIA_EXIT_SAVED_TO *e = &s_saved_to[i];
        if (!e->used || (e->kind == kind && e->index == index)) continue;
        hit = fdc_fileid_same(&e->id, target);
    }
    g_mutex_unlock(&s_lock);
    return hit;
}


/**
 * @brief Zapamatuje si cíl úspěšného "Save as" média (nahradí dřívější cíl téhož média).
 *
 * @param kind  Médium.
 * @param index Číslo média.
 * @param path  Cíl (soubor už existuje, identita se zjistí ze souborového systému).
 */
static void media_exit_saved_to_record(en_MEDIA_UNSAVED_KIND kind, int index, const char *path)
{
    g_mutex_lock(&s_lock);
    int slot = -1;
    for (int i = 0; i < MEDIA_EXIT_ITEMS_MAX; i++) {
        if (s_saved_to[i].used && s_saved_to[i].kind == kind && s_saved_to[i].index == index) slot = i;
    }
    for (int i = 0; i < MEDIA_EXIT_ITEMS_MAX && slot < 0; i++) {
        if (!s_saved_to[i].used) slot = i;
    }
    if (slot >= 0) {
        st_MEDIA_EXIT_SAVED_TO *e = &s_saved_to[slot];
        if (e->used) fdc_fileid_clear(&e->id);
        memset(e, 0, sizeof(*e));
        e->used = true;
        e->kind = kind;
        e->index = index;
        fdc_fileid_init(&e->id, path);
    }
    g_mutex_unlock(&s_lock);
}


/**
 * @brief Koliduje cíl "Save as..." se souborem média, jiným otevřeným souborem hostitele nebo s obnovovací kopií?
 *
 * Porovnává s identitou z vložení i s dnešní identitou cesty média (soubor
 * mohl za běhu vzniknout nebo se vyměnit). Kromě disket a Quick Disku
 * hlídá soubory, které emulátor drží otevřené pro zápis nebo čte jako
 * obsah média: zálohy RAM disků, obraz připojeného ROM Disku (emulátor ho jen
 * čte, přepis by ale uživateli soubor zničil), pásku kazety, obrazy disků IDE8
 * a GIDE, výstup tiskárny, kořen SD karty Unicard a cíle dřívějších "Save as".
 *
 * @param target Identita cíle.
 * @param path   Cíl (UTF-8; pro kontrolu kořene SD karty).
 * @param kind   Ukládané médium.
 * @param index  Číslo ukládaného média.
 * @return Anglický důvod odmítnutí (statický řetězec), NULL = bez kolize.
 * @pre Zámek stavu zařízení drží volající (čte stav médií).
 */
static const char *media_exit_save_as_collision(const st_FDC_FILEID *target, const char *path,
                                                en_MEDIA_UNSAVED_KIND kind, int index)
{
#if MZARCH == 800
    if (media_exit_same_path(target, rrd_path()))
        return "the file is the mounted RRD 1.1 image";
    if (media_exit_same_path(target, rrd_rescue_path()))
        return "the file is a recovery copy kept by the emulator; choose another file";
#endif
#if CFG_HWEXT_HAVE_FDC
    for (unsigned f = 0; f < FDC_INSTANCE_COUNT; f++) {
        for (unsigned n = 0; n < FDC_NUM_DRIVES; n++) {
            st_FDDrive *drv = &g_fdc[f].drive[n];
            if (!drv->handler_valid) continue;
            const bool self = (kind == MEDIA_UNSAVED_KIND_FDD) && (index == FDC_GLOBAL_DRIVE_NO(f, n));
            if (drv->file_backed && (fdc_fileid_same(&drv->fileid, target) || media_exit_same_path(target, drv->filename)))
                return self ? "the file is the original image of this medium; choose another file"
                            : "the file is the image of another inserted medium (FDD drive)";
            if (media_exit_same_path(target, fdc_drive_rescue_path(&g_fdc[f], n)))
                return "the file is a recovery copy kept by the emulator; choose another file";
        }
    }
#endif
#if CFG_HWEXT_HAVE_QDISK
    if (g_qdisk.handler_valid) {
        const bool self = (kind == MEDIA_UNSAVED_KIND_QD);
        if (g_qdisk.file_backed && (fdc_fileid_same(&g_qdisk.fileid, target)
                                    || media_exit_same_path(target, g_qdisk.filename)))
            return self ? "the file is the original image of this medium; choose another file"
                        : "the file is the image of another inserted medium (Quick Disk)";
        if (media_exit_same_path(target, qdisk_rescue_path()))
            return "the file is a recovery copy kept by the emulator; choose another file";
    }
    if (media_exit_same_path(target, qdisk_aux_filename()))
        return "the file is the image of another inserted medium (second Quick Disk drive)";
#endif
#if CFG_HWEXT_HAVE_RAMDISK
    if (ramdisk_file_writer(target))
        return "the file is the backup file of an inserted RAM disk";
#endif
#if CFG_HWEXT_HAVE_ROMDISK
    if (g_romdisk.state == ROMDISK_STATE_CONNECTED && g_romdisk.filepath && g_romdisk.filepath[0]) {
        /* cesta vůči cfg_dir jako při čtení obrazu */
        char *resolved = g_sdlapp ? sdlapp_paths_resolve_cfg(g_sdlapp->paths, g_romdisk.filepath)
                                  : g_strdup(g_romdisk.filepath);
        const bool same = media_exit_same_path(target, resolved);
        g_free(resolved);
        if (same) return "the file is the image of the connected ROM Disk";
    }
#endif
    if (media_exit_same_path(target, g_cmt.last_filename))
        return "the file is the inserted cassette tape";
#if CFG_HWEXT_HAVE_IDE8
    for (int d = 0; d < IDE8_DRIVES_COUNT; d++) {
        const st_IDE8_DRIVE *drv = &g_ide8.drive[d];
        if (drv->connected != IDE8_STATE_CONNECTED || !drv->image_path) continue;
        /* ide8_drive_open_image() otevírá cestu převedenou vůči cfg_dir */
        char *resolved = g_sdlapp ? sdlapp_paths_resolve_cfg(g_sdlapp->paths, drv->image_path)
                                  : g_strdup(drv->image_path);
        const bool same = media_exit_same_path(target, resolved);
        g_free(resolved);
        if (same) return "the file is the image of an inserted IDE8 hard disk";
    }
#endif
#if CFG_HWEXT_HAVE_GIDE
    for (int d = 0; d < GIDE_UNITS; d++) {
        if (fdc_fileid_same(&g_gide.drive[d].img.id, target) || media_exit_same_path(target, gide_drive_open_path(d)))
            return "the file is the image of an inserted GIDE hard disk";
    }
#endif
    if (g_printer.fp && media_exit_same_path(target, g_printer.filename))
        return "the file is the output file of the printer";
    const char *out_col = media_exit_output_collision(target);
    if (out_col) return out_col;
    if (UNICARD_TEST_IS_CONNECTED
        && (media_exit_path_inside(path, unicard_get_sd_root_dirpath())
            || media_exit_path_inside_by_id(path, unicard_get_sd_root_dirpath())))
        return "the file is inside the SD card folder of the Unicard (the emulated computer can change it); "
               "choose another folder";
    if (media_exit_saved_to_other(target, kind, index))
        return "the image of another medium was saved to this file just now; choose another file";
    return NULL;
}


const char *media_exit_file_in_use(const char *path)
{
    st_FDC_FILEID target;
    memset(&target, 0, sizeof(target));
    fdc_fileid_init(&target, path);
    const bool took_lock = !device_state_lock_held();
    if (took_lock) device_state_lock();
    /* číslo -1 nemá žádné médium, nic se tedy nepočítá za vlastní soubor */
    const char *why = media_exit_save_as_collision(&target, path, MEDIA_UNSAVED_KIND_FDD, -1);
    if (took_lock) device_state_unlock();
    fdc_fileid_clear(&target);
    return why;
}


/**
 * @brief Zapíše celý obraz do souboru přes dočasný soubor a ověří ho čtením zpět.
 *
 * Obraz se zapíše do nového jedinečného souboru vedle cíle (`<cíl>.XXXXXX`,
 * g_mkstemp_full(): výhradně nový, `O_EXCL`), synchronizuje s úložištěm
 * (nepodporovaná synchronizace se nepočítá), zavře s kontrolou, přečte celý
 * zpět a porovná délku i bajty. Teprve pak nahradí cíl přejmenováním
 * (g_rename(); GLib na Windows MoveFileExW s MOVEFILE_REPLACE_EXISTING,
 * ověřeno testem media-exit: přepis existujícího cíle i cíle jen pro
 * čtení, který nahrazení odmítne).
 *
 * @param path   Cíl (UTF-8).
 * @param data   Obraz.
 * @param size   Délka obrazu v bajtech.
 * @param reason Výstup anglického důvodu chyby (beze změny při úspěchu).
 * @param rsize  Velikost @p reason.
 * @return true = cíl obsahuje celý obraz (ověřeno před nahrazením).
 * @post Při chybě dočasný soubor neexistuje a cíl (existující i neexistující)
 *       je beze změny.
 */
static bool media_exit_write_verified(const char *path, const uint8_t *data, size_t size, char *reason, size_t rsize)
{
    if (g_file_test(path, G_FILE_TEST_IS_DIR)) {
        g_strlcpy(reason, "the chosen path is a directory", rsize);
        return false;
    }
    const char *stage = "can't create a temporary file next to the chosen file";
    int err = 0;
    gchar *tmp = g_strdup_printf("%s.XXXXXX", path);
    int fd = g_mkstemp_full(tmp, O_RDWR | O_BINARY, 0666);
    bool ok = (fd >= 0);
    if (!ok) err = errno;
    size_t done = 0;
    while (ok && done < size) {
        size_t chunk = (size - done > (1u << 20)) ? (1u << 20) : (size - done);
#ifdef MZTEST_HEADLESS
        if (s_test_save_as_fault == MEDIA_EXIT_TEST_SAVE_AS_FAULT_WRITE && done > 0) {
            ok = false;
            err = ENOSPC;
            stage = "can't write the file";
            break;
        }
        if (s_test_save_as_fault == MEDIA_EXIT_TEST_SAVE_AS_FAULT_WRITE && chunk > 1) chunk /= 2;
#endif
#ifdef _WIN32
        const int w = _write(fd, data + done, (unsigned) chunk);
#else
        const ssize_t w = write(fd, data + done, chunk);
#endif
        if (w <= 0) {
            ok = false;
            err = (w < 0) ? errno : ENOSPC;
            stage = "can't write the file";
            break;
        }
        done += (size_t) w;
    }
    if (ok && MEDIA_EXIT_FSYNC(fd) != 0) {
        const int e = errno;
        bool unsupported = (e == EINVAL);
#ifdef ENOTSUP
        if (e == ENOTSUP) unsupported = true;
#endif
#ifdef EOPNOTSUPP
        if (e == EOPNOTSUPP) unsupported = true;
#endif
        if (!unsupported) {
            ok = false;
            err = e;
            stage = "can't synchronize the file with the storage";
        }
    }
    if (fd >= 0) {
#ifdef _WIN32
        const int c = _close(fd);
#else
        const int c = close(fd);
#endif
        if (c != 0 && ok) {
            ok = false;
            err = errno;
            stage = "can't close the file";
        }
    }
    bool reason_set = false;
    if (ok) {
        gchar *back = NULL;
        gsize len = 0;
        GError *gerr = NULL;
        if (!g_file_get_contents(tmp, &back, &len, &gerr)) {
            ok = false;
            reason_set = true;
            g_snprintf(reason, rsize, "the file was written but cannot be read back (%s)",
                       gerr ? gerr->message : "unknown error");
            g_clear_error(&gerr);
        } else if (len != size || memcmp(back, data, size) != 0) {
            ok = false;
            reason_set = true;
            g_strlcpy(reason, "the file read back does not match the image (verification failed)", rsize);
        }
        g_free(back);
    }
    if (ok) {
        int rc;
#ifdef MZTEST_HEADLESS
        if (s_test_save_as_fault == MEDIA_EXIT_TEST_SAVE_AS_FAULT_REPLACE) {
            rc = -1;
            errno = EACCES;
        } else
#endif
        rc = g_rename(tmp, path);
        if (rc != 0) {
            ok = false;
            err = errno;
            stage = "can't replace the chosen file";
        }
    }
    if (!ok && !reason_set)
        g_snprintf(reason, rsize, "%s (%s)", stage, g_strerror(err));
    if (!ok && fd >= 0) (void) g_unlink(tmp);
    g_free(tmp);
    return ok;
}


#ifdef MZTEST_HEADLESS
void media_exit_test_save_as_fault(en_MEDIA_EXIT_TEST_SAVE_AS_FAULT fault)
{
    s_test_save_as_fault = fault;
}
#endif


bool media_exit_save_as(en_MEDIA_UNSAVED_KIND kind, int index, uint32_t generation, const char *path,
                        st_MEDIA_EXIT_SAVE_AS *out)
{
    memset(out, 0, sizeof(*out));
    out->kind = kind;
    out->index = index;
    out->generation = generation;
    if (path) g_strlcpy(out->path, path, sizeof(out->path));
    char name[32];
    media_unsaved_kind_name(kind, index, name, sizeof(name));

    const bool took_lock = !device_state_lock_held();
    if (took_lock) device_state_lock();

    const st_HANDLER *h = NULL;
#if MZARCH == 800
    st_HANDLER rrd_handler = {0};
    if (kind == MEDIA_UNSAVED_KIND_RRD && index == 0 && g_rrd.image) {
        rrd_handler.type = HANDLER_TYPE_MEMORY;
        rrd_handler.spec.memspec.ptr = g_rrd.image;
        rrd_handler.spec.memspec.size = RRD_IMAGE_SIZE;
        h = &rrd_handler;
    }
#endif
#if CFG_HWEXT_HAVE_FDC
    if (kind == MEDIA_UNSAVED_KIND_FDD && index >= 0 && index < FDC_INSTANCE_COUNT * FDC_NUM_DRIVES) {
        st_FDDrive *drv = &g_fdc[index / FDC_NUM_DRIVES].drive[index % FDC_NUM_DRIVES];
        if (drv->handler_valid) h = &drv->handler;
    }
#endif
#if CFG_HWEXT_HAVE_QDISK
    if (kind == MEDIA_UNSAVED_KIND_QD && index == 0 && g_qdisk.handler_valid) h = &g_qdisk.handler;
#endif

    if (!path || !path[0]) {
        g_strlcpy(out->reason, "no file was chosen (or the path is too long)", sizeof(out->reason));
    } else if (strlen(path) >= sizeof(out->path)) {
        g_strlcpy(out->reason, "the file path is too long", sizeof(out->reason));
    } else if (!h || media_unsaved_generation(kind, index) != generation) {
        g_strlcpy(out->reason, "the medium was ejected or replaced", sizeof(out->reason));
    } else if (h->type != HANDLER_TYPE_MEMORY || !h->spec.memspec.ptr || !h->spec.memspec.size) {
        g_strlcpy(out->reason, "the medium has no image in memory", sizeof(out->reason));
    } else {
        st_FDC_FILEID target;
        memset(&target, 0, sizeof(target));
        fdc_fileid_init(&target, path);
        const char *col = media_exit_save_as_collision(&target, path, kind, index);
        fdc_fileid_clear(&target);
        if (col)
            g_strlcpy(out->reason, col, sizeof(out->reason));
        else
            out->ok = media_exit_write_verified(path, h->spec.memspec.ptr, h->spec.memspec.size, out->reason,
                                                sizeof(out->reason));
        if (out->ok) media_exit_saved_to_record(kind, index, path);
    }

    if (took_lock) device_state_unlock();
    if (out->ok) {
        out->reason[0] = 0;
        fprintf(stderr, "[EXIT] %s: the complete current image was saved as '%s'; open this file next time\n",
                name, out->path);
    } else {
        fprintf(stderr, "[EXIT] %s: saving the image as '%s' failed: %s\n", name, out->path, out->reason);
    }
    return out->ok;
}


/**
 * @brief Funkce zásahu media_exit_request_save_as(): uložení a výsledek pro UI.
 *
 * @param a i[0] = druh média, i[1] = číslo, i[2] = generace vložení, str = cíl.
 * @return 0 = uloženo a ověřeno, -1 = chyba nebo odmítnutí.
 * @pre Emu vlákno v device_request_poll() (zámek stavu zařízení drží poll).
 */
static int media_exit_save_as_exec(const st_DEVICE_REQ_ARGS *a)
{
    st_MEDIA_EXIT_SAVE_AS *r = g_new0(st_MEDIA_EXIT_SAVE_AS, 1);
    const bool ok = media_exit_save_as((en_MEDIA_UNSAVED_KIND) a->i[0], a->i[1], (uint32_t) a->i[2], a->str, r);
    r->seq = device_request_current_seq();
    g_mutex_lock(&s_lock);
    s_save_as = *r;
    s_save_as_ready = true;
    g_mutex_unlock(&s_lock);
    g_free(r);
    return ok ? 0 : -1;
}


uint32_t media_exit_request_save_as(en_MEDIA_UNSAVED_KIND kind, int index, uint32_t generation, const char *path)
{
    st_DEVICE_REQ_ARGS a;
    /* příliš dlouhá cesta: prázdný argument, provedení ohlásí chybu */
    if (!path || strlen(path) >= MEDIA_UNSAVED_PATH_MAX || !device_request_args_set_str(&a, path))
        (void) device_request_args_set_str(&a, "");
    a.i[0] = (int) kind;
    a.i[1] = index;
    a.i[2] = (int) generation;
    return device_request_submit_host("media_exit_save_as", media_exit_save_as_exec, &a);
}


bool media_exit_take_save_as(st_MEDIA_EXIT_SAVE_AS *out)
{
    g_mutex_lock(&s_lock);
    const bool got = s_save_as_ready;
    if (got) {
        *out = s_save_as;
        s_save_as_ready = false;
    }
    g_mutex_unlock(&s_lock);
    return got;
}
