/**
 * @file snapshot_mgr.c
 * @brief Snapshot Manager — registrace komponent, orchestrace save/load
 */

#include "snapshot_mgr.h"
#include "state_rev.h"
#include "replay.h"
#include "snapshot_io.h"
#include "snapshot_xml.h"
#include "snapshot_screenshot.h"

#include "emulator.h"
#include "cfgmain.h"
#include "mzarch/mzarch.h"
#include "mzarch/mzarch_config.h"
#include "hw-generic/devbus/devbus.h"

/* RAM fast-path rebuild po dokončení loadu (jen MZ-800, viz závěr
 * snapshot_load_through_io). */
#if MZARCH == 800
#include "mzarch/mz800/memory/mz800_memory.h"
#include "hw-generic/ramdisk/rrd.h"
#endif
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
#include "debugger/trace/eventlog.h"
#endif

#include "snapshot/snapshot_media.h"
#if CFG_HWEXT_HAVE_RAMDISK
#include "hw-generic/ramdisk/ramdisk.h"
#endif
#if CFG_HWEXT_HAVE_QDISK
#include "hw-generic/qdisk/qdisk.h"
#endif
#include "hw-generic/unicard/unicard.h"

#include <glib.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
#include "debugger/trace/ramlog.h"
#include "hw-generic/gdg/gdg.h" /* gdg_get_total_ticks(): čas načteného stavu pro ramlog */
#include "debugger/trace/cputrack.h"
#include "debugger/coverage/coverage.h"
#include "debugger/coverage/coverage_hook.h"
#endif


/* ========================================================================= */
/*                        Globální nastavení                                 */
/* ========================================================================= */

st_SNAPSHOT_SETTINGS g_snapshot_settings = {
    .include_ramdisk = false,
    .include_memext = true,
    .compression_level = 6,
    .default_directory = "",
    .quicksave_filename = "quicksave",
    .quicksave_mode = 0,        /* Basic */
    .quicksave_max_slots = 5,
    /* Default: po loadu/quickloadu nechat emulaci v pauze. Uživatel typicky
     * chce načtený stav nejdřív vidět/prozkoumat, ne ho hned rozběhnout.
     * Lze přepnout v Snapshot Setup dialogu (Always Run / Always Pause /
     * Previous State). */
    .load_resume_mode = SNAPSHOT_RESUME_ALWAYS_PAUSE,
    .quickload_resume_mode = SNAPSHOT_RESUME_ALWAYS_PAUSE,
};


/* ========================================================================= */
/*                         Registr komponent                                 */
/* ========================================================================= */

#define SNAPSHOT_MAX_COMPONENTS 32

static struct {
    const char *name;
    en_SNAPSHOT_PRIORITY priority;
    snapshot_save_cb_t save_cb;
    snapshot_load_cb_t load_cb;
    bool is_optional;
} g_snapshot_registry[SNAPSHOT_MAX_COMPONENTS];

static int g_snapshot_registry_count = 0;


int snapshot_register_component(const char *name,
                                en_SNAPSHOT_PRIORITY priority,
                                snapshot_save_cb_t save_cb,
                                snapshot_load_cb_t load_cb,
                                bool is_optional)
{
    if (g_snapshot_registry_count >= SNAPSHOT_MAX_COMPONENTS) {
        SNAP_ERR("mgr", "component registry is full (max %d)", SNAPSHOT_MAX_COMPONENTS);
        return -1;
    }

    /* Najít správnou pozici pro vložení (seřazeno dle priority) */
    int pos = g_snapshot_registry_count;
    for (int i = 0; i < g_snapshot_registry_count; i++) {
        if (priority < g_snapshot_registry[i].priority) {
            pos = i;
            break;
        }
    }

    /* Posunout existující záznamy */
    for (int i = g_snapshot_registry_count; i > pos; i--) {
        g_snapshot_registry[i] = g_snapshot_registry[i - 1];
    }

    /* Vložit nový záznam */
    g_snapshot_registry[pos].name = name;
    g_snapshot_registry[pos].priority = priority;
    g_snapshot_registry[pos].save_cb = save_cb;
    g_snapshot_registry[pos].load_cb = load_cb;
    g_snapshot_registry[pos].is_optional = is_optional;
    g_snapshot_registry_count++;

    return 0;
}


int snapshot_mgr_get_component_count(void)
{
    return g_snapshot_registry_count;
}


const char *snapshot_mgr_get_component_name(int index)
{
    if (index < 0 || index >= g_snapshot_registry_count) return NULL;
    return g_snapshot_registry[index].name;
}


/* ========================================================================= */
/*                         Manifest save/load                                */
/* ========================================================================= */

/**
 * Uložení manifestu do archivu
 */
static en_SNAPSHOT_RESULT snapshot_save_manifest(st_SNAPSHOT_CONTEXT *ctx,
                                                  const char *description,
                                                  const char *checksum)
{
    snapshot_xml_writer_t *w = snapshot_xml_writer_new();
    snapshot_xml_write_header(w);

    /* Kořenový element s verzí formátu */
    char ver_str[16];
    snprintf(ver_str, sizeof(ver_str), "%d", SNAPSHOT_FORMAT_VERSION);
    snapshot_xml_open_element_attr(w, "mzs_snapshot", "version", ver_str);

    /* Identifikace emulátoru */
    snapshot_xml_open_element(w, "emulator");
    snapshot_xml_write_string(w, "name", MZARCH_NAME "emu");
    snapshot_xml_write_string(w, "version", CFGMAIN_EMULATOR_VERSION);
    snapshot_xml_write_string(w, "build_date", cfgmain_get_build_date());
    snapshot_xml_close_element(w); /* /emulator */

    /* Architektura */
    snapshot_xml_write_int(w, "architecture", MZARCH);

    /* Metadata */
    /* cfgmain_create_timestamp() vrací statický buffer — nepoužívat g_free! */
    const char *timestamp = cfgmain_create_timestamp();
    snapshot_xml_write_string(w, "created", timestamp ? timestamp : "unknown");

    snapshot_xml_write_string(w, "description", description ? description : "");

    /* Nastavení snapshotu */
    snapshot_xml_open_element(w, "settings");
    snapshot_xml_write_bool(w, "include_ramdisk", g_snapshot_settings.include_ramdisk);
    snapshot_xml_write_bool(w, "include_memext", g_snapshot_settings.include_memext);
    snapshot_xml_close_element(w); /* /settings */

    /* SHA-256 checksum — jako element s atributem a child elementem pro hodnotu */
    if (checksum) {
        snapshot_xml_open_element_attr(w, "checksum", "algorithm", "sha256");
        snapshot_xml_write_string(w, "value", checksum);
        snapshot_xml_close_element(w);
    }

    snapshot_xml_close_element(w); /* /mzs_snapshot */

    char *xml = snapshot_xml_writer_finish(w);

    en_SNAPSHOT_RESULT res = snapshot_io_write_xml(ctx->io, "manifest.xml", xml);
    g_free(xml);
    return res;
}


/**
 * Načtení manifestu z archivu
 */
static en_SNAPSHOT_RESULT snapshot_load_manifest_from_io(snapshot_io_t *io,
                                                          st_SNAPSHOT_METADATA *metadata)
{
    char *xml = NULL;
    en_SNAPSHOT_RESULT result = snapshot_io_read_xml(io, "manifest.xml", &xml);
    if (result != SNAPSHOT_OK) return result;

    snapshot_xml_reader_t *r = snapshot_xml_reader_new(xml);
    if (!r) {
        g_free(xml);
        return SNAPSHOT_ERR_XML_PARSE;
    }

    /* Vstoupit do kořenového elementu */
    if (!snapshot_xml_enter_element(r, "mzs_snapshot")) {
        snapshot_xml_reader_free(r);
        g_free(xml);
        return SNAPSHOT_ERR_XML_PARSE;
    }

    /* Verze formátu z atributu */
    char *version_str = NULL;
    if (snapshot_xml_read_attr(r, "version", &version_str)) {
        metadata->format_version = (uint32_t)atoi(version_str);
        g_free(version_str);
    } else {
        metadata->format_version = 1;
    }

    /* Emulator info */
    if (snapshot_xml_enter_element(r, "emulator")) {
        char *ver = NULL;
        if (snapshot_xml_read_string(r, "version", &ver)) {
            snprintf(metadata->emulator_version, sizeof(metadata->emulator_version), "%s", ver);
            g_free(ver);
        }
        snapshot_xml_leave_element(r);
    }

    /* Architektura */
    snapshot_xml_read_int(r, "architecture", &metadata->architecture);

    /* Časové razítko */
    char *created = NULL;
    if (snapshot_xml_read_string(r, "created", &created)) {
        snprintf(metadata->created, sizeof(metadata->created), "%s", created);
        g_free(created);
    }

    /* Popis */
    char *desc = NULL;
    if (snapshot_xml_read_string(r, "description", &desc)) {
        snprintf(metadata->description, sizeof(metadata->description), "%s", desc);
        g_free(desc);
    }

    /* Checksum — uložen jako <checksum algorithm="sha256"><value>HASH</value></checksum> */
    if (snapshot_xml_enter_element(r, "checksum")) {
        char *cs_value = NULL;
        if (snapshot_xml_read_string(r, "value", &cs_value)) {
            snprintf(metadata->checksum, sizeof(metadata->checksum), "%s", cs_value);
            g_free(cs_value);
        }
        snapshot_xml_leave_element(r);
    }

    snapshot_xml_leave_element(r); /* /mzs_snapshot */
    snapshot_xml_reader_free(r);
    g_free(xml);

    return SNAPSHOT_OK;
}


/* ========================================================================= */
/*                         Textový popis chyby                               */
/* ========================================================================= */

const char *snapshot_result_to_string(en_SNAPSHOT_RESULT result)
{
    switch (result) {
        case SNAPSHOT_OK:               return "OK";
        case SNAPSHOT_ERR_IO:           return "I/O error";
        case SNAPSHOT_ERR_ZIP:          return "ZIP archive error";
        case SNAPSHOT_ERR_XML_PARSE:    return "XML parse error";
        case SNAPSHOT_ERR_XML_WRITE:    return "XML write error";
        case SNAPSHOT_ERR_VERSION:      return "Unsupported snapshot version";
        case SNAPSHOT_ERR_ARCHITECTURE: return "Incompatible architecture";
        case SNAPSHOT_ERR_MISSING_FILE: return "Missing file in archive";
        case SNAPSHOT_ERR_CORRUPTED:    return "Data corrupted (checksum mismatch)";
        case SNAPSHOT_ERR_COMPONENT:    return "Component save/load error";
        case SNAPSHOT_ERR_ALLOC:        return "Memory allocation error";
        case SNAPSHOT_ERR_EXTERNAL_REF: return "Missing external reference";
        case SNAPSHOT_ERR_NOT_PAUSED:   return "Emulator is not paused";
        case SNAPSHOT_ERR_REPLAY_ACTIVE: return "Not allowed while recording or playing a replay";
        case SNAPSHOT_ERR_EXISTS:       return "The file already exists";
        case SNAPSHOT_ERR_UNSAVED_MEDIA: return "Unsaved changes: the snapshot would close an inserted disk whose changes cannot be saved; "
                                                "nothing was loaded. Make the file writable (or free disk space) and try again, or eject the disk without saving first";
        default:                        return "Unknown error";
    }
}


/* ========================================================================= */
/*                        Inicializace / ukončení                            */
/* ========================================================================= */

void snapshot_init(void)
{
    g_snapshot_registry_count = 0;

    /* Registrace všech handlerů */
    snap_z80_register();
    snap_memory_register();
    snap_gdg_register();
    snap_mzarch_register();
    snap_framebuffer_register();
    snap_vramctrl_register();

    snap_ctc8253_register();
    snap_pio8255_register();
    snap_psg_register();

#if HAVE_PIOZ80
    snap_pioz80_register();
#endif

    snap_audio_register();
    snap_videorec_register(); /* za "audio": při stejné prioritě rozhoduje pořadí registrace */

    snap_cmt_register();

#if CFG_HWEXT_HAVE_FDC
    snap_fdc_register();
#endif

#if CFG_HWEXT_HAVE_QDISK
    snap_qdisk_register();
#endif

#if CFG_HWEXT_HAVE_RAMDISK
    snap_ramdisk_register();
#endif

#if CFG_HWEXT_HAVE_IDE8
    snap_ide8_register();
#endif

#if CFG_HWEXT_HAVE_GIDE
    snap_gide_register();
#endif

#if 1 /* MEMEXT */
    snap_memext_register();
#endif

    snap_unicard_register();

#if CFG_HWEXT_HAVE_ROMDISK
    /* za "unicard": ROM Disk nastaví i volbu zavaděče karty (boot_srom) */
    snap_romdisk_register();
#endif
#if MZARCH == 800
    rrd_register_snapshot();
#endif

    /* Volitelná zařízení devbus: jen při inicializovaném devbus (v D1 jen
     * MZ-700), jinak se komponenta neregistruje. */
    devbus_snap_register();

    snap_hwconfig_register();

    fprintf(stderr, "Snapshot: registered %d component(s)\n", g_snapshot_registry_count);
}


void snapshot_exit(void)
{
    g_snapshot_registry_count = 0;
}


/* ========================================================================= */
/*                        Save / Load                                        */
/* ========================================================================= */

/**
 * Společná save logika - zápis všech komponent + screenshot + manifest
 *
 * Pracuje výhradně přes opaque @ref snapshot_io_t handle, takže nezávisí
 * na tom, zda je backed file nebo paměťovým bufferem. Volající (file
 * varianta nebo buffer varianta) si handle otevře a po návratu zavře sám.
 *
 * @param io Otevřený writer handle
 * @param description Popis snapshotu (může být NULL)
 * @return SNAPSHOT_OK při úspěchu
 *
 * @pre Emulátor musí být v pauze (kontroluje volající).
 * @pre @p io musí být platný writer handle.
 */
static en_SNAPSHOT_RESULT snapshot_save_through_io(snapshot_io_t *io,
                                                   const char *description)
{
    st_SNAPSHOT_CONTEXT ctx = {
        .io = io,
        .format_version = SNAPSHOT_FORMAT_VERSION,
        .architecture = MZARCH,
        .saving = true
    };

    en_SNAPSHOT_RESULT result;

    /* 1. Zavolat save handlery všech registrovaných komponent (priorita) */
    for (int i = 0; i < g_snapshot_registry_count; i++) {
        result = g_snapshot_registry[i].save_cb(&ctx);
        if (result != SNAPSHOT_OK) {
            SNAP_ERR("save", "error in component '%s': %s",
                     g_snapshot_registry[i].name,
                     snapshot_result_to_string(result));
            return result;
        }
    }

    /* 2. Uložit screenshot framebufferu (nepovinné) */
    result = snapshot_screenshot_save(io);
    if (result != SNAPSHOT_OK) {
        SNAP_WARN("save", "failed to save screenshot: %s",
                  snapshot_result_to_string(result));
        /* pokračujeme i při chybě */
    }

    /* 3. Vypočítat SHA-256 checksum ze zapsaných dat */
    char *checksum = snapshot_io_compute_checksum(io);

    /* 4. Uložit manifest (poslední, obsahuje checksum) */
    result = snapshot_save_manifest(&ctx, description, checksum);
    g_free(checksum);

    return result;
}


en_SNAPSHOT_RESULT snapshot_hash_components(const char *const *names, size_t count,
                                            char *out_hex, size_t out_size)
{
    if (out_hex && out_size) out_hex[0] = '\0';
    if (!names || !out_hex || out_size < 65) return SNAPSHOT_ERR_IO;

    st_SNAPSHOT_CONTEXT ctx = {
        .io = snapshot_io_open_hash(),
        .format_version = SNAPSHOT_FORMAT_VERSION,
        .architecture = MZARCH,
        .saving = true,
        .for_hash = true
    };

    /* Pořadí podle registru (priority), ne podle @p names: výsledek tak
     * nezávisí na pořadí v seznamu volajícího. */
    for (int i = 0; i < g_snapshot_registry_count; i++) {
        bool wanted = false;
        for (size_t n = 0; n < count && !wanted; n++) {
            if (names[n] && strcmp(names[n], g_snapshot_registry[i].name) == 0) wanted = true;
        }
        if (!wanted) continue;
        en_SNAPSHOT_RESULT result = g_snapshot_registry[i].save_cb(&ctx);
        if (result != SNAPSHOT_OK) {
            SNAP_ERR("hash", "error in component '%s': %s",
                     g_snapshot_registry[i].name, snapshot_result_to_string(result));
            snapshot_io_close(ctx.io);
            return result;
        }
    }
    return snapshot_io_close_hash(ctx.io, out_hex, out_size);
}


/**
 * @brief Uloží snapshot do souboru (tělo snapshot_save() a snapshot_save_new()).
 * @param filepath    Cíl.
 * @param description Popis, smí být NULL.
 * @param overwrite   true = existující soubor nahradit.
 * @return Viz snapshot_save() a snapshot_save_new().
 */
static en_SNAPSHOT_RESULT snapshot_save_file(const char *filepath, const char *description, bool overwrite)
{
    /* 1. Ověřit safe-point: emulátor v pauze NEBO dedikovaný snapshot
     * safe-point (0019). Druhý kanál umožňuje BP-action FWD_SNAPSHOT
     * z pokračujícího BP, aniž by sahal na paused (= actual_frames fix). */
    if (!EMULATOR_TEST_PAUSED && !EMULATOR_TEST_SNAPSHOT_SAFEPOINT)
        return SNAPSHOT_ERR_NOT_PAUSED;

    /* 2. Otevřít ZIP archiv pro zápis do dočasného souboru */
    snapshot_io_t *io = snapshot_io_open_write(filepath,
                                              g_snapshot_settings.compression_level);
    if (!io) return SNAPSHOT_ERR_IO;

    /* 3. Společná save logika */
    en_SNAPSHOT_RESULT result = snapshot_save_through_io(io, description);
    if (result != SNAPSHOT_OK) {
        snapshot_io_close(io);
        return result;
    }

    /* 4. Zavřít archiv a nahradit cíl */
    result = snapshot_io_commit(io, overwrite);
    if (result != SNAPSHOT_OK) return result;

    fprintf(stderr, "Snapshot: saved to '%s'\n", filepath);
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    /* Vlna 5 Commit 31 - SYS lifecycle event do Event Viewer. */
    eventlog_sys_event ( EVENTLOG_SYS_SNAPSHOT_SAVE, eventlog_filename_hash ( filepath ) );
#endif
    return SNAPSHOT_OK;
}


en_SNAPSHOT_RESULT snapshot_save(const char *filepath, const char *description)
{
    return snapshot_save_file(filepath, description, true);
}


en_SNAPSHOT_RESULT snapshot_save_new(const char *filepath, const char *description)
{
    return snapshot_save_file(filepath, description, false);
}


en_SNAPSHOT_RESULT snapshot_save_to_buffer(const char *description,
                                           uint8_t **out_data,
                                           size_t *out_size)
{
    if (out_data) *out_data = NULL;
    if (out_size) *out_size = 0;

    if (!out_data || !out_size) return SNAPSHOT_ERR_IO;

    /* 1. Ověřit safe-point: pauza NEBO dedikovaný snapshot safe-point
     * (jako snapshot_save; checkpoint záznamu vstupů v bodě hranice snímku). */
    if (!EMULATOR_TEST_PAUSED && !EMULATOR_TEST_SNAPSHOT_SAFEPOINT) return SNAPSHOT_ERR_NOT_PAUSED;

    /* 2. Otevřít ZIP archiv pro zápis do paměti */
    snapshot_io_t *io = snapshot_io_open_write_buffer(
            g_snapshot_settings.compression_level);
    if (!io) return SNAPSHOT_ERR_IO;

    /* 3. Společná save logika */
    en_SNAPSHOT_RESULT result = snapshot_save_through_io(io, description);
    if (result != SNAPSHOT_OK) {
        snapshot_io_close(io);
        return result;
    }

    /* 4. Extrakce hotových dat (close + alokace + memcpy) */
    result = snapshot_io_close_to_buffer(io, out_data, out_size);
    if (result != SNAPSHOT_OK) return result;

    fprintf(stderr, "Snapshot: saved to buffer (%zu B)\n", *out_size);
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    /* SYS lifecycle event - bez filepath, použijeme nulový hash */
    eventlog_sys_event(EVENTLOG_SYS_SNAPSHOT_SAVE, 0);
#endif
    return SNAPSHOT_OK;
}


/** @brief Volby právě probíhajícího načtení (en_SNAPSHOT_LOAD_FLAGS), mimo něj 0. */
static unsigned s_load_flags = SNAPSHOT_LOAD_F_NONE;

static void snapshot_after_components_loaded(void);

/**
 * Společná load logika - manifest + checksum + komponenty
 *
 * Pracuje výhradně přes opaque @ref snapshot_io_t handle. Volající
 * (file varianta nebo buffer varianta) si handle otevře a po návratu
 * zavře sám.
 *
 * @param io Otevřený reader handle
 * @return SNAPSHOT_OK při úspěchu
 *
 * @pre Emulátor musí být v pauze (kontroluje volající).
 * @pre @p io musí být platný reader handle.
 */
/* ========================================================================= */
/*                 Smíření stavu zařízení po načtení (E25 P1)                */
/* ========================================================================= */

/**
 * @brief Stav zařízení z doby před načtením, který potřebuje smíření (E25 P1).
 *
 * Handlery zapisují připojení a typ zařízení přímo (mimo přechodové
 * funkce); co bylo před načtením, si handlery jiného zařízení nepamatují.
 * Platí od snapshot_reconcile_begin() do snapshot_reconcile_end() (jedno
 * načtení, emu vlákno v pauze).
 */
static struct {
    int card_connected;     /**< 1 = karta Unicard byla připojená. */
    unsigned qd_connected;  /**< `g_qdisk.connected` (volba Quick Disku na stroji). */
    unsigned qd_type;       /**< `g_qdisk.type`. */
} s_reconcile_pre;


/**
 * @brief Zapamatuje stav před načtením (volá se před prvním handlerem).
 *
 * Zahájí i režim ustoupení RAM disků (ramdisk_writers_yield_begin(), E25b):
 * obraz karty, který handler připojí, se při kolizi souboru neodmítne,
 * ustoupí médium uživatele.
 */
static void snapshot_reconcile_begin(void)
{
#if CFG_HWEXT_HAVE_RAMDISK
    ramdisk_writers_yield_begin();
#endif
    s_reconcile_pre.card_connected = (g_unicard.connected == UNICARD_CONNECTION_CONNECTED) ? 1 : 0;
#if CFG_HWEXT_HAVE_QDISK
    s_reconcile_pre.qd_connected = g_qdisk.connected;
    s_reconcile_pre.qd_type = g_qdisk.type;
#else
    s_reconcile_pre.qd_connected = 0;
    s_reconcile_pre.qd_type = 0;
#endif
}


/**
 * @brief Krok smíření po handlerech všech komponent (E25 P1).
 *
 * Handlery (snap_ramdisk.c, snap_qdisk.c, snap_unicard.c) zapisují
 * připojení, typ a velikost zařízení přímo a obcházejí tak přechodové
 * funkce. Po posledním handleru (i když načtení skončí chybou pozdější
 * komponenty) se invarianty obnoví v tomto pořadí:
 *  1. RAM disky (ramdisk_after_snapshot_load()): Pezik 0E8h proti MZ-1R18
 *     uživatele a overlay karty, svázání záloh Peziků, jeden zapisovatel
 *     na soubor;
 *  2. karta Unicard (unicard_after_snapshot_load()): volba Quick Disku
 *     uživatele, když snapshot kartu připojil.
 * RAM disky jdou první: karta tu RAM disk nemění a Quick Disk na RAM
 * disku nezávisí. Nakonec skončí režim ustoupení RAM disků (E25b).
 * @pre Emu vlákno v pauze, snapshot_reconcile_begin() před handlery.
 */
static void snapshot_reconcile_end(void)
{
#if CFG_HWEXT_HAVE_RAMDISK
    ramdisk_after_snapshot_load();
#endif
    unicard_after_snapshot_load(s_reconcile_pre.card_connected, s_reconcile_pre.qd_connected,
                                s_reconcile_pre.qd_type);
#if CFG_HWEXT_HAVE_RAMDISK
    ramdisk_writers_yield_end();
#endif
}


/**
 * @brief Kontrola před načtením: média, která by handlery zavřely, smí zavřít? (rc-save2 F3)
 *
 * Handler Quick Disku zavře vložený obraz, když snapshot mění druh
 * mechaniky (snap_qdisk_load()); dřív bez kontroly a změny, které nešlo
 * uložit, se ztratily. Kontrola je uloží předem (snap_qdisk_load_precheck())
 * a načtení odmítne dřív, než se cokoliv změní. Jiná média handlery
 * nezavírají (diskety snapshot nemění).
 * @param io Otevřený snapshot.
 * @return SNAPSHOT_OK, nebo SNAPSHOT_ERR_UNSAVED_MEDIA (nic se nezměnilo).
 * @pre Emu vlákno v pauze.
 */
static en_SNAPSHOT_RESULT snapshot_load_precheck_media(snapshot_io_t *io)
{
#if MZARCH == 800
    if (!snapshot_media_is_replay_load() && !rrd_flush()) return SNAPSHOT_ERR_UNSAVED_MEDIA;
#endif
#if CFG_HWEXT_HAVE_QDISK
    return snap_qdisk_load_precheck(io);
#else
    (void)io;
    return SNAPSHOT_OK;
#endif
}


static en_SNAPSHOT_RESULT snapshot_load_through_io(snapshot_io_t *io)
{
    /* Revize stavu (state_rev.h, Z5): i načtení, které selže uprostřed,
     * stav mohlo změnit. */
    STATE_REV_BUMP(STATE_REV_SRC_SNAPSHOT);

    /* 1. Načíst a ověřit manifest */
    st_SNAPSHOT_METADATA metadata;
    memset(&metadata, 0, sizeof(metadata));
    en_SNAPSHOT_RESULT result = snapshot_load_manifest_from_io(io, &metadata);
    if (result != SNAPSHOT_OK) return result;

    /* 2. Ověřit kompatibilitu architektury */
    if (metadata.architecture != MZARCH) {
        SNAP_ERR("load", "incompatible architecture: snapshot=%d, emulator=%d",
                 metadata.architecture, MZARCH);
        return SNAPSHOT_ERR_ARCHITECTURE;
    }

    /* 3. Ověřit SHA-256 checksum */
    if (metadata.checksum[0] != '\0') {
        char *computed = snapshot_io_compute_checksum(io);
        if (computed && g_strcmp0(computed, metadata.checksum) != 0) {
            SNAP_ERR("load", "checksum mismatch - snapshot was modified or corrupted");
            g_free(computed);
            return SNAPSHOT_ERR_CORRUPTED;
        }
        g_free(computed);
    }

    /* 4. Média, která by načtení zavřelo, se nejdřív uloží; když to nejde,
     * nenačte se nic (rc-save2 F3, dřív se zavřela bez kontroly). */
    result = snapshot_load_precheck_media(io);
    if (result != SNAPSHOT_OK) return result;

    /* 5. Vytvořit kontext */
    st_SNAPSHOT_CONTEXT ctx = {
        .io = io,
        .format_version = metadata.format_version,
        .architecture = metadata.architecture,
        .saving = false
    };

    /* 6. Zavolat load handlery všech registrovaných komponent (priorita).
     * Handlery médií (fdc, qdisk) při tom sbírají řádky souhrnné zprávy
     * o tom, čím se vložená média liší od médií ze snapshotu
     * (snapshot_media.h); zpráva se ukáže po handlerech, i když načtení
     * skončí chybou pozdější komponenty. Snapshoty záznamu vstupů zprávu
     * nemají. */
    snapshot_media_notice_begin();
    snapshot_reconcile_begin();
    for (int i = 0; i < g_snapshot_registry_count; i++) {
        result = g_snapshot_registry[i].load_cb(&ctx);
        if (result != SNAPSHOT_OK) {
            if (g_snapshot_registry[i].is_optional) {
                SNAP_WARN("load", "optional component '%s': %s",
                          g_snapshot_registry[i].name,
                          snapshot_result_to_string(result));
                continue;
            }
            SNAP_ERR("load", "error in component '%s': %s",
                     g_snapshot_registry[i].name,
                     snapshot_result_to_string(result));
            /* Část stroje je už ze snapshotu: krok zpět před načtení by
             * navázal na jiný stav (úspěšné načtení řeže volající). */
            replay_hist_note_cut("snapshot_loaded");
            /* i rozpracované načtení musí splnit invarianty zařízení */
            snapshot_reconcile_end();
            if (!snapshot_media_is_replay_load()) snapshot_media_notice_show();
            return result;
        }
    }
    snapshot_reconcile_end();
    if (!snapshot_media_is_replay_load()) snapshot_media_notice_show();

    snapshot_after_components_loaded();
    return SNAPSHOT_OK;
}


/**
 * @brief Kroky po načtení stavu všech komponent (společné pro .mzs a checkpoint).
 *
 * Přestavba RAM fast-path, odvozený stav devbus, překreslení obrazovky
 * (bez SNAPSHOT_LOAD_F_NO_SCREEN_REFRESH v `s_load_flags`), videozáznam
 * a háčky nástrojů debuggeru (ramlog, pokrytí, cputrack sync).
 *
 * @pre Stav všech komponent je načtený; vlákno emulátoru v pauze.
 */
static void snapshot_after_components_loaded(void)
{
    /* Po obnově kompletního stavu bezpodmínečně přepočítat RAM fast-path
     * page-table. snap_gdg obnovuje regDMD surovým přiřazením (mimo
     * banking-switch cestu s rebuildem) a běží AŽ PO snap_memory, jehož
     * reconnect_ram tedy rebuildoval ještě nad starým DMD; snap_memext
     * (další reconnect) běžet nemusí. Bez tohoto by jádro až do nejbližšího
     * banking/DMD switche používalo tabulku z doby před loadem = tichý
     * přístup mimo obnovené mapování. */
#if MZARCH == 800
#ifdef MZ800EMU_CFG_RAM_FASTPATH
    mz800_ram_fastpath_rebuild();
#endif
#endif

    /* Po obnově celého stavu vynutit kompletní překreslení obrazovky z nově
     * načteného VRAM/GDG stavu. Snapshot se typicky načítá do pauzy, kdy se
     * framebuffer neaktualizuje, takže bez tohoto refreshe by obraz na ploše
     * zůstal starý. Core funkce mzarch_forced_full_screen_refresh() funguje
     * i v buildu bez debuggeru (dřív byl ekvivalent jen v debuggeru přes
     * debugger_forced_screen_update). Společná cesta pro file i buffer load
     * (quickload) - pokrývá všechny varianty jedním voláním. */
    /* Zařízení devbus přepočítají odvozený stav (např. generátor znaků)
     * před plným překreslením; bez inicializovaného devbus okamžitý návrat. */
    devbus_after_load();

    /* Návrat v čase (SNAPSHOT_LOAD_F_NO_SCREEN_REFRESH): framebuffer ze
     * snapshotu zůstane, překreslení z VRAM by přepsalo už vykreslené řádky
     * rozpracovaného snímku (změny palety a borderu během snímku). */
    if (!(s_load_flags & SNAPSHOT_LOAD_F_NO_SCREEN_REFRESH))
        mzarch_forced_full_screen_refresh();

    /* Video záznam: retake nebo šev (časová osa emulace se právě změnila). */
    snap_videorec_after_load();

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    /* Záznam zápisů: záznamy patří k předchozímu stavu - vyprázdnit (nový
     * segment, běžící záznam pokračuje); krok zpět záznamy jen ořízne na
     * čas načteného stavu (ramlog_trim_on_load). */
    ramlog_after_load(gdg_get_total_ticks());
    /* Pokrytí kódu: načtení snapshotu (i rewind a seek přehrávání) je
     * nespojitost běhu; data se nemažou, jen se započte. */
    coverage_note_discontinuity();
    /* Rozdělený řetěz prefixů DD/FD v načteném stavu (z80 im0_seq). */
    coverage_hook_sync_cpu();
    /* cputrack v3: obnovené registry = synchronizační záznam (i u checkpointu
     * přehrávání mimo dbgapi). */
    cputrack_sync_check();
#endif
}


/* ========================================================================= */
/*                     Surový checkpoint v paměti                            */
/* ========================================================================= */

/** @brief Jméno položky hlavičky surového checkpointu. */
#define SNAPSHOT_CKPT_HEADER_ENTRY "checkpoint.bin"

/** @brief Značka hlavičky surového checkpointu ("MZCK" little endian). */
#define SNAPSHOT_CKPT_MAGIC 0x4B435A4Du

/** @brief Verze formátu surového checkpointu (jen paměť procesu, nikdy soubor). */
#define SNAPSHOT_CKPT_VERSION 1u

/** @brief Jméno komponenty framebufferu v registru (SNAPSHOT_CKPT_F_NO_FRAMEBUFFER). */
#define SNAPSHOT_CKPT_FB_COMPONENT "framebuffer"

/**
 * @brief Hlavička surového checkpointu (položka SNAPSHOT_CKPT_HEADER_ENTRY).
 *
 * @invariant `magic` == SNAPSHOT_CKPT_MAGIC; formát je platný jen v procesu,
 *            který checkpoint vytvořil.
 */
typedef struct st_SNAPSHOT_CKPT_HEADER {
    uint32_t magic;          /**< SNAPSHOT_CKPT_MAGIC. */
    uint32_t version;        /**< SNAPSHOT_CKPT_VERSION. */
    int32_t architecture;    /**< MZARCH při uložení. */
    uint32_t flags;          /**< en_SNAPSHOT_CKPT_FLAGS při uložení. */
} st_SNAPSHOT_CKPT_HEADER;


/**
 * @brief Přečte hlavičku checkpointu.
 * @return true = hlavička je a má správnou značku.
 */
static bool snapshot_ckpt_read_header(const st_SNAPSHOT_RAW *raw, st_SNAPSHOT_CKPT_HEADER *h)
{
    snapshot_io_t *io = snapshot_io_open_read_raw(raw);
    if (!io) return false;
    en_SNAPSHOT_RESULT r = snapshot_io_read_bin_into(io, SNAPSHOT_CKPT_HEADER_ENTRY, (uint8_t *)h, sizeof(*h));
    snapshot_io_close(io);
    return r == SNAPSHOT_OK && h->magic == SNAPSHOT_CKPT_MAGIC;
}


bool snapshot_checkpoint_has_framebuffer(const st_SNAPSHOT_RAW *raw)
{
    st_SNAPSHOT_CKPT_HEADER h;
    if (!snapshot_ckpt_read_header(raw, &h)) return false;
    return !(h.flags & SNAPSHOT_CKPT_F_NO_FRAMEBUFFER);
}


en_SNAPSHOT_RESULT snapshot_checkpoint_save(unsigned flags, const st_SNAPSHOT_RAW *base, size_t *page_bytes,
                                            st_SNAPSHOT_RAW **out_raw)
{
    if (out_raw) *out_raw = NULL;
    if (!out_raw) return SNAPSHOT_ERR_IO;
    if (!EMULATOR_TEST_PAUSED && !EMULATOR_TEST_SNAPSHOT_SAFEPOINT) return SNAPSHOT_ERR_NOT_PAUSED;

    st_SNAPSHOT_CONTEXT ctx = {
        .io = snapshot_io_open_write_raw(base, page_bytes),
        .format_version = SNAPSHOT_FORMAT_VERSION,
        .architecture = MZARCH,
        .saving = true,
        .for_checkpoint = true
    };

    st_SNAPSHOT_CKPT_HEADER h = {
        .magic = SNAPSHOT_CKPT_MAGIC,
        .version = SNAPSHOT_CKPT_VERSION,
        .architecture = MZARCH,
        .flags = flags
    };
    en_SNAPSHOT_RESULT result = snapshot_io_write_bin(ctx.io, SNAPSHOT_CKPT_HEADER_ENTRY,
                                                      (const uint8_t *)&h, sizeof(h));
    for (int i = 0; (result == SNAPSHOT_OK) && (i < g_snapshot_registry_count); i++) {
        if ((flags & SNAPSHOT_CKPT_F_NO_FRAMEBUFFER)
            && strcmp(g_snapshot_registry[i].name, SNAPSHOT_CKPT_FB_COMPONENT) == 0) continue;
        result = g_snapshot_registry[i].save_cb(&ctx);
        if (result != SNAPSHOT_OK) {
            SNAP_ERR("checkpoint", "error in component '%s': %s",
                     g_snapshot_registry[i].name, snapshot_result_to_string(result));
        }
    }
    if (result != SNAPSHOT_OK) {
        snapshot_io_close(ctx.io);
        return result;
    }
    return snapshot_io_close_to_raw(ctx.io, out_raw);
}


en_SNAPSHOT_RESULT snapshot_checkpoint_load(const st_SNAPSHOT_RAW *raw, unsigned flags)
{
    if (!raw) return SNAPSHOT_ERR_IO;
    if (!EMULATOR_TEST_PAUSED) return SNAPSHOT_ERR_NOT_PAUSED;

    st_SNAPSHOT_CKPT_HEADER h;
    if (!snapshot_ckpt_read_header(raw, &h)) return SNAPSHOT_ERR_CORRUPTED;
    if (h.version != SNAPSHOT_CKPT_VERSION) return SNAPSHOT_ERR_VERSION;
    if (h.architecture != MZARCH) return SNAPSHOT_ERR_ARCHITECTURE;

    /* Revize stavu (state_rev.h, Z5): i načtení, které selže uprostřed,
     * stav mohlo změnit. */
    STATE_REV_BUMP(STATE_REV_SRC_SNAPSHOT);

    st_SNAPSHOT_CONTEXT ctx = {
        .io = snapshot_io_open_read_raw(raw),
        .format_version = SNAPSHOT_FORMAT_VERSION,
        .architecture = MZARCH,
        .saving = false,
        .for_checkpoint = true
    };

    /* Komponenty v pořadí registru jako snapshot_load_through_io();
     * zpráva o médiích jen mimo načtení záznamu vstupů. */
    en_SNAPSHOT_RESULT result = SNAPSHOT_OK;
    snapshot_media_notice_begin();
    snapshot_reconcile_begin();
    for (int i = 0; i < g_snapshot_registry_count; i++) {
        if ((h.flags & SNAPSHOT_CKPT_F_NO_FRAMEBUFFER)
            && strcmp(g_snapshot_registry[i].name, SNAPSHOT_CKPT_FB_COMPONENT) == 0) continue;
        result = g_snapshot_registry[i].load_cb(&ctx);
        if (result != SNAPSHOT_OK) {
            if (g_snapshot_registry[i].is_optional) {
                SNAP_WARN("checkpoint", "optional component '%s': %s",
                          g_snapshot_registry[i].name, snapshot_result_to_string(result));
                result = SNAPSHOT_OK;
                continue;
            }
            SNAP_ERR("checkpoint", "error in component '%s': %s",
                     g_snapshot_registry[i].name, snapshot_result_to_string(result));
            break;
        }
    }
    /* smíření zařízení i po chybě komponenty (E25 P1) */
    snapshot_reconcile_end();
    if (!snapshot_media_is_replay_load()) snapshot_media_notice_show();
    snapshot_io_close(ctx.io);
    if (result != SNAPSHOT_OK) return result;

    s_load_flags = flags;
    snapshot_after_components_loaded();
    s_load_flags = SNAPSHOT_LOAD_F_NONE;
    return SNAPSHOT_OK;
}


en_SNAPSHOT_RESULT snapshot_load(const char *filepath)
{
    /* 1. Ověřit, že je emulátor v pauze */
    if (!EMULATOR_TEST_PAUSED) return SNAPSHOT_ERR_NOT_PAUSED;

    /* 2. Otevřít ZIP archiv pro čtení */
    snapshot_io_t *io = snapshot_io_open_read(filepath);
    if (!io) return SNAPSHOT_ERR_IO;

    /* 3. Společná load logika */
    en_SNAPSHOT_RESULT result = snapshot_load_through_io(io);

    /* 4. Zavřít archiv */
    snapshot_io_close(io);

    if (result == SNAPSHOT_OK) {
        fprintf(stderr, "Snapshot: loaded from '%s'\n", filepath);
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
        /* Vlna 5 Commit 31 - SYS lifecycle event do Event Viewer. */
        eventlog_sys_event ( EVENTLOG_SYS_SNAPSHOT_LOAD, eventlog_filename_hash ( filepath ) );
#endif
    }
    return result;
}


en_SNAPSHOT_RESULT snapshot_load_from_buffer_ex(const uint8_t *data, size_t size, unsigned flags)
{
    s_load_flags = flags;
    en_SNAPSHOT_RESULT r = snapshot_load_from_buffer(data, size);
    s_load_flags = SNAPSHOT_LOAD_F_NONE;
    return r;
}


en_SNAPSHOT_RESULT snapshot_load_from_buffer(const uint8_t *data, size_t size)
{
    if (!data || size == 0) return SNAPSHOT_ERR_IO;

    /* 1. Ověřit, že je emulátor v pauze */
    if (!EMULATOR_TEST_PAUSED) return SNAPSHOT_ERR_NOT_PAUSED;

    /* 2. Otevřít ZIP archiv pro čtení z paměti */
    snapshot_io_t *io = snapshot_io_open_read_buffer(data, size);
    if (!io) return SNAPSHOT_ERR_ZIP;

    /* 3. Společná load logika */
    en_SNAPSHOT_RESULT result = snapshot_load_through_io(io);

    /* 4. Zavřít archiv */
    snapshot_io_close(io);

    if (result == SNAPSHOT_OK) {
        fprintf(stderr, "Snapshot: loaded from buffer (%zu B)\n", size);
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
        eventlog_sys_event(EVENTLOG_SYS_SNAPSHOT_LOAD, 0);
#endif
    }
    return result;
}


en_SNAPSHOT_RESULT snapshot_read_metadata(const char *filepath,
                                         st_SNAPSHOT_METADATA *metadata)
{
    snapshot_io_t *io = snapshot_io_open_read(filepath);
    if (!io) return SNAPSHOT_ERR_IO;

    memset(metadata, 0, sizeof(*metadata));
    en_SNAPSHOT_RESULT result = snapshot_load_manifest_from_io(io, metadata);

    snapshot_io_close(io);
    return result;
}


en_SNAPSHOT_RESULT snapshot_extract_screenshot(const char *filepath,
                                              uint8_t **png_data,
                                              size_t *png_size)
{
    snapshot_io_t *io = snapshot_io_open_read(filepath);
    if (!io) return SNAPSHOT_ERR_IO;

    en_SNAPSHOT_RESULT result;

    if (!snapshot_io_entry_exists(io, "screenshot.png")) {
        snapshot_io_close(io);
        return SNAPSHOT_ERR_MISSING_FILE;
    }

    result = snapshot_io_read_bin(io, "screenshot.png", png_data, png_size);
    snapshot_io_close(io);
    return result;
}


en_SNAPSHOT_RESULT snapshot_recalculate_checksum(const char *filepath)
{
    /* TODO: implementovat v pozdější fázi — vyžaduje otevření, přepočet a
     * znovuzápis manifestu, což je netriviální s minizip-ng */
    (void)filepath;
    SNAP_WARN("recalc", "checksum recompute not yet implemented");
    return SNAPSHOT_ERR_IO;
}
