/**
 * @file snap_ide8.c
 * @brief Snapshot handler: IDE8 HDD - uložení a načtení stavu IDE řadiče
 *
 * Připojení disků (connected) je stav stroje: snapshot ho obnoví pro běh,
 * INI ([IDE8] hdd0_connected, hdd1_connected) si drží volbu uživatele
 * (snapshot_config_pin_ini_value).
 *
 * Snapshot žádný obraz neotvírá, disk pracuje nad tím, který je právě
 * otevřený. Při načtení uživatelem to musí být týž soubor jako ve
 * snapshotu, jinak by program psal do obrazu, se kterým jeho paměť
 * nepočítá: disk se odpojí a řekne to souhrnná zpráva o médiích
 * (snapshot_media.h). Velikost se neporovnává, obraz zápisem roste.
 * Checkpoint a startovní snapshot záznamu vstupů mají obrazy připravené
 * a cestu neporovnávají.
 *
 * Nečitelný nebo neplatný stav se odmítne celý. Komponenta je nepovinná,
 * stroj tedy běží dál s pamětí a procesorem ze snapshotu; disky se proto
 * odpojí. total_blocks se nenačítá, patří k otevřenému souboru.
 */

#include "snapshot/snapshot_mgr.h"
#include "snapshot/snapshot_xml.h"
#include "snapshot/snapshot_config.h"
#include "snapshot/snapshot_media.h"

#if CFG_HWEXT_HAVE_IDE8

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <glib.h>

#include "main.h"
#include "libs/sdlapp/sdlapp.h"
#include "baseui/baseui.h"
#include "device_request.h"
#include "hw-generic/ide8/ide8.h"
#include "i18n.h"

/** @brief Položka se stavem řadiče. */
#define IDE8_ENTRY_XML "devices/ide8.xml"
/** @brief Položka s buffery sektoru obou disků za sebou. */
#define IDE8_ENTRY_CACHE "devices/ide8_cache.bin"

/**
 * @brief Snapshot rozebraný do paměti; do řadiče se přenese až po úplné kontrole.
 *
 * Z disků platí jen pole, která se ukládají (fp, total_blocks, id a cesty
 * otevřeného obrazu jsou nulové).
 */
typedef struct st_IDE8_SNAP
{
    st_IDE8 state;                   /**< registry řadiče a disků */
    char *path[IDE8_DRIVES_COUNT];   /**< cesty obrazů (vlastní struktura), NULL smí být jen u odpojeného disku */
} st_IDE8_SNAP;


/**
 * @brief Uloží registry řadiče, disků a cesty jejich obrazů.
 *
 * U otevřeného obrazu se ukládá jeho skutečná cesta převedená vůči
 * cfg_dir, u odpojeného disku cesta z INI.
 */
static en_SNAPSHOT_RESULT snap_ide8_save(st_SNAPSHOT_CONTEXT *ctx)
{
    snapshot_xml_writer_t *w = snapshot_xml_writer_new();
    snapshot_xml_write_header(w);

    snapshot_xml_open_element(w, "ide8_state");

    /* Společné registry řadiče */
    snapshot_xml_write_int(w, "selected", (int)g_ide8.selected);
    snapshot_xml_write_hex8(w, "regSECTOR_COUNT", g_ide8.regSECTOR_COUNT);
    snapshot_xml_write_hex8(w, "regSECTOR", g_ide8.regSECTOR);
    snapshot_xml_write_hex16(w, "regCYLINDER", g_ide8.regCYLINDER);
    snapshot_xml_write_hex8(w, "regHEAD", g_ide8.regHEAD);
    snapshot_xml_write_hex8(w, "regFEATURES", g_ide8.regFEATURES);

    /* Jednotlivé disky */
    for (int i = 0; i < IDE8_DRIVES_COUNT; i++) {
        char elem_name[16];
        snprintf(elem_name, sizeof(elem_name), "drive_%d", i);
        snapshot_xml_open_element(w, elem_name);

        const st_IDE8_DRIVE *drv = &g_ide8.drive[i];

        snapshot_xml_write_int(w, "connected", (int)drv->connected);
        snapshot_xml_write_int(w, "geo_c", drv->geo_c);
        snapshot_xml_write_int(w, "geo_h", drv->geo_h);
        snapshot_xml_write_int(w, "geo_s", drv->geo_s);
        snapshot_xml_write_int(w, "data_pos", drv->data_pos);
        snapshot_xml_write_int(w, "sector_count", drv->sector_count);
        snapshot_xml_write_int(w, "cmd", (int)drv->cmd);
        snapshot_xml_write_int(w, "addressing", (int)drv->addressing);
        snapshot_xml_write_int(w, "busmode", (int)drv->busmode);
        snapshot_xml_write_hex8(w, "status", drv->status);
        snapshot_xml_write_hex32(w, "block", drv->block);
        snapshot_xml_write_hex32(w, "total_blocks", drv->total_blocks);

        char *path = drv->image_path ? sdlapp_paths_resolve_cfg(g_sdlapp->paths, drv->image_path)
                                     : g_strdup(drv->filepath ? drv->filepath : "");
        snapshot_xml_write_string(w, "filepath", path);
        g_free(path);

        snapshot_xml_close_element(w); /* drive_N */
    }

    snapshot_xml_close_element(w); /* ide8_state */

    char *xml = snapshot_xml_writer_finish(w);
    en_SNAPSHOT_RESULT res = snapshot_io_write_xml(ctx->io, IDE8_ENTRY_XML, xml);
    g_free(xml);
    if (res != SNAPSHOT_OK) return res;

    /* Uložení cache obou disků jako jeden binární soubor */
    uint8_t cache_combined[IDE8_SECTOR_SIZE * IDE8_DRIVES_COUNT];
    for (int i = 0; i < IDE8_DRIVES_COUNT; i++) {
        memcpy(cache_combined + (i * IDE8_SECTOR_SIZE),
               g_ide8.drive[i].cache, IDE8_SECTOR_SIZE);
    }
    res = snapshot_io_write_bin(ctx->io, IDE8_ENTRY_CACHE,
                                cache_combined, sizeof(cache_combined));

    return res;
}


/**
 * @brief Přečte povinné celé číslo v mezích.
 * @param r    Vstup XML na rodičovském elementu.
 * @param name Jméno elementu.
 * @param min  Nejmenší povolená hodnota.
 * @param max  Největší povolená hodnota.
 * @param out  Výstup; mění se jen při úspěchu.
 * @return false = element chybí nebo hodnota nevyhovuje (vypíše se na stderr).
 */
static bool read_int(snapshot_xml_reader_t *r, const char *name, int min, int max, int *out)
{
    int v;
    if (snapshot_xml_read_int(r, name, &v) && v >= min && v <= max) {
        *out = v;
        return true;
    }
    SNAP_ERR("ide8", "missing or invalid value of '%s' in " IDE8_ENTRY_XML, name);
    return false;
}

/**
 * @brief Přečte registry jednoho disku a cestu jeho obrazu.
 *
 * Meze přijmou každý stav, do kterého se řadič dostane, i stav z verzí do
 * 2.0.8: ty u počtu 0 počítaly od 0 dolů (0, -1, ...), zbytek do 256 se
 * tu dopočítá, a po příkazu WRITE na neplatnou adresu zůstaly v zápisu bez
 * žádosti o data - takový přenos se zruší.
 * @param r    Vstup XML na elementu `ide8_state`.
 * @param unit Disk.
 * @param s    Výstup; cestu uvolní volající.
 * @return false = chybějící nebo neplatný údaj.
 */
static bool read_drive(snapshot_xml_reader_t *r, int unit, st_IDE8_SNAP *s)
{
    st_IDE8_DRIVE *drv = &s->state.drive[unit];
    char name[16];
    snprintf(name, sizeof(name), "drive_%d", unit);
    if (!snapshot_xml_enter_element(r, name)) {
        SNAP_ERR("ide8", "missing element '%s' in " IDE8_ENTRY_XML, name);
        return false;
    }

    int connected = 0, cmd = 0, addressing = 0, busmode = 0;
    bool ok = read_int(r, "connected", 0, 1, &connected) && read_int(r, "geo_c", 0, 0xFFFF, &drv->geo_c) &&
              read_int(r, "geo_h", 0, 16, &drv->geo_h) && read_int(r, "geo_s", 0, 0xFF, &drv->geo_s) &&
              read_int(r, "data_pos", 0, IDE8_SECTOR_SIZE + 1, &drv->data_pos) &&
              read_int(r, "sector_count", G_MININT, IDE8_MAX_SECTOR_COUNT, &drv->sector_count) &&
              read_int(r, "cmd", 0, 0xFF, &cmd) && read_int(r, "addressing", 0, 1, &addressing) &&
              read_int(r, "busmode", 0, 1, &busmode) && snapshot_xml_read_hex8(r, "status", &drv->status) &&
              snapshot_xml_read_hex32(r, "block", &drv->block);
    /* prázdnou cestu (odpojený disk) čtečka hlásí jako chybějící */
    if (ok && !snapshot_xml_read_string(r, "filepath", &s->path[unit])) ok = (connected == 0);
    snapshot_xml_leave_element(r);

    drv->connected = (en_IDE8_STATE)connected;
    drv->cmd = (en_IDE8_CMD)cmd;
    drv->addressing = (en_IDE8_ADDRESSING)addressing;
    drv->busmode = (en_IDE8_BUSMODE)busmode;
    bool transfer = (cmd == IDE8_CMD_SECTOR_READ || cmd == IDE8_CMD_SECTOR_WRITE);
    if (!ok || (!transfer && cmd != IDE8_CMD_NONE && cmd != IDE8_CMD_RESET && cmd != IDE8_CMD_SET_FEATURES)) {
        SNAP_ERR("ide8", "invalid state of HDD%d in " IDE8_ENTRY_XML, unit);
        return false;
    }
    if (transfer && (drv->data_pos >= IDE8_SECTOR_SIZE || !(drv->status & IDE8_STS_DRQ))) {
        drv->cmd = IDE8_CMD_NONE;
        drv->status &= (uint8_t)~IDE8_STS_DRQ;
        transfer = false;
    }
    if (drv->cmd == IDE8_CMD_SECTOR_WRITE && drv->sector_count <= -IDE8_MAX_SECTOR_COUNT) {
        /* všech 256 sektorů je zapsaných, verze do 2.0.8 jen nepoznala konec */
        drv->cmd = IDE8_CMD_NONE;
        drv->status &= (uint8_t)~IDE8_STS_DRQ;
        transfer = false;
    }
    if (drv->sector_count < 0) drv->sector_count = transfer ? MAX(0, drv->sector_count + IDE8_MAX_SECTOR_COUNT) : 0;
    else if (drv->sector_count == 0 && drv->cmd == IDE8_CMD_SECTOR_WRITE) drv->sector_count = IDE8_MAX_SECTOR_COUNT;
    return true;
}

/**
 * @brief Přečte obě položky snapshotu a zkontroluje je; stavu řadiče se nedotkne.
 * @param io Otevřený snapshot, který má položku IDE8_ENTRY_XML.
 * @param s  Výstup, předem vynulovaný; cesty uvolní volající i při chybě.
 * @return SNAPSHOT_OK; SNAPSHOT_ERR_XML_PARSE u chybějícího nebo neplatného
 *         údaje, jinak chyba čtení položky.
 */
static en_SNAPSHOT_RESULT parse(snapshot_io_t *io, st_IDE8_SNAP *s)
{
    char *xml = NULL;
    en_SNAPSHOT_RESULT res = snapshot_io_read_xml(io, IDE8_ENTRY_XML, &xml);
    if (res != SNAPSHOT_OK) return res;
    snapshot_xml_reader_t *r = snapshot_xml_reader_new(xml);
    g_free(xml);
    if (!r) return SNAPSHOT_ERR_XML_PARSE;

    int selected = 0;
    bool ok = snapshot_xml_enter_element(r, "ide8_state") &&
              read_int(r, "selected", 0, IDE8_DRIVES_COUNT - 1, &selected) &&
              snapshot_xml_read_hex8(r, "regSECTOR_COUNT", &s->state.regSECTOR_COUNT) &&
              snapshot_xml_read_hex8(r, "regSECTOR", &s->state.regSECTOR) &&
              snapshot_xml_read_hex16(r, "regCYLINDER", &s->state.regCYLINDER) &&
              snapshot_xml_read_hex8(r, "regHEAD", &s->state.regHEAD) &&
              snapshot_xml_read_hex8(r, "regFEATURES", &s->state.regFEATURES) && s->state.regHEAD <= 0x0F;
    s->state.selected = (en_IDE8_DRIVE)selected;
    for (int i = 0; ok && i < IDE8_DRIVES_COUNT; i++) ok = read_drive(r, i, s);
    snapshot_xml_reader_free(r);
    if (!ok) {
        SNAP_ERR("ide8", "invalid controller state in " IDE8_ENTRY_XML);
        return SNAPSHOT_ERR_XML_PARSE;
    }

    uint8_t cache[IDE8_SECTOR_SIZE * IDE8_DRIVES_COUNT];
    res = snapshot_io_read_bin_into(io, IDE8_ENTRY_CACHE, cache, sizeof(cache));
    if (res != SNAPSHOT_OK) return res;
    for (int i = 0; i < IDE8_DRIVES_COUNT; i++)
        memcpy(s->state.drive[i].cache, cache + i * IDE8_SECTOR_SIZE, IDE8_SECTOR_SIZE);
    return SNAPSHOT_OK;
}

/**
 * @brief Je soubor ze snapshotu ten, který má disk právě otevřený?
 * @param drv  Disk s otevřeným obrazem.
 * @param path Cesta ze snapshotu; relativní (verze do 2.0.8) platí vůči cfg_dir.
 * @return true = tentýž soubor, i zapsaný jinou cestou.
 */
static bool same_file(const st_IDE8_DRIVE *drv, const char *path)
{
    if (!path[0]) return false;
    char *resolved = sdlapp_paths_resolve_cfg(g_sdlapp->paths, path);
    st_FDC_FILEID id;
    fdc_fileid_init(&id, resolved);
    const bool same = fdc_fileid_same(&drv->id, &id);
    fdc_fileid_clear(&id);
    g_free(resolved);
    return same;
}

/**
 * @brief Přidá do zprávy o médiích řádek o disku, který po načtení připojený nebude.
 * @param unit      Disk.
 * @param snap_path Cesta ze snapshotu, NULL = disk v něm nebyl nebo se nepřečetla.
 * @pre Obraz, který se odpojí, je ještě otevřený.
 */
static void notice_drive(int unit, const char *snap_path)
{
    const char *empty_tr = baseui_translate(N_("empty"));
    char *was, *now, *line_en, *line_tr;
    snapshot_media_notice_names(snap_path, g_ide8.drive[unit].image_path, &was, &now);
    if (now) {
        line_en = g_strdup_printf("IDE8 HDD%d: %s (%s was disconnected)", unit, was ? was : "empty", now);
        line_tr = g_strdup_printf(baseui_translate(N_("IDE8 HDD%d: %s (%s was disconnected)")), unit,
                                  was ? was : empty_tr, now);
        snapshot_media_notice_add_disconnected(line_en, line_tr);
    } else {
        line_en = g_strdup_printf("IDE8 HDD%d: %s (now: %s)", unit, was ? was : "empty", "empty");
        line_tr = g_strdup_printf(baseui_translate(N_("IDE8 HDD%d: %s (now: %s)")), unit, was ? was : empty_tr,
                                  empty_tr);
        snapshot_media_notice_add(line_en, line_tr);
    }
    g_free(line_en);
    g_free(line_tr);
    g_free(was);
    g_free(now);
}

/** @brief Zavře obraz disku jen pro běh: v INI zůstane volba uživatele. */
static void detach_drive(int unit)
{
    const char *key = (unit == IDE8_DRIVE_MASTER) ? "hdd0_connected" : "hdd1_connected";
    st_IDE8_DRIVE *drv = &g_ide8.drive[unit];
    const unsigned ini_connected = snapshot_config_user_value("IDE8", key, (unsigned)drv->connected);
    ide8_drive_close_image(drv);
    snapshot_config_pin_ini_value("IDE8", key, ini_connected);
}

/**
 * @brief Převezme stav jednoho disku z rozebraného snapshotu.
 *
 * Disk, který ve snapshotu nebyl nebo k němu není otevřený správný obraz,
 * se odpojí; jeho registry se obnoví i tak.
 * @param unit Disk.
 * @param s    Rozebraný a zkontrolovaný snapshot.
 * @param user true = načtení uživatelem: porovnat soubor a rozdíl ohlásit.
 */
static void apply_drive(int unit, const st_IDE8_SNAP *s, bool user)
{
    st_IDE8_DRIVE *drv = &g_ide8.drive[unit];
    const st_IDE8_DRIVE *snap = &s->state.drive[unit];
    const bool was = (snap->connected == IDE8_STATE_CONNECTED);
    const char *why = NULL;
    if (was && !drv->fp) why = "no disk image is open";
    else if (was && user && !same_file(drv, s->path[unit])) why = "another disk image is open";
    if (why) {
        SNAP_WARN("ide8", "HDD%d was '%s' in the snapshot, but %s; the disk stays disconnected", unit, s->path[unit], why);
    }
    if (why || !was) {
        if (user && (was || drv->fp)) notice_drive(unit, was ? s->path[unit] : NULL);
        detach_drive(unit);
    }

    drv->geo_c = snap->geo_c;
    drv->geo_h = snap->geo_h;
    drv->geo_s = snap->geo_s;
    memcpy(drv->cache, snap->cache, sizeof(drv->cache));
    drv->data_pos = snap->data_pos;
    drv->sector_count = snap->sector_count;
    drv->cmd = snap->cmd;
    drv->addressing = snap->addressing;
    drv->busmode = snap->busmode;
    drv->status = snap->status;
    drv->block = snap->block;
    ide8_drive_check_transfer(drv);
}

/**
 * @brief Načte stav řadiče; chybějící položka ho nechá být.
 *
 * Snapshot se nejdřív celý rozebere a zkontroluje. Při chybě se z něj
 * nepřevezme nic a obrazy obou disků se zavřou (viz úvod souboru).
 * @param ctx Kontext načtení.
 * @return SNAPSHOT_OK (i s diskem, který nešlo obnovit), jinak chyba z parse().
 * @pre Emu vlákno v pauze. Zámek stavu zařízení vezme, když ho volající
 *      nedrží: cesty otevřených obrazů čte vlákno UI.
 */
static en_SNAPSHOT_RESULT snap_ide8_load(st_SNAPSHOT_CONTEXT *ctx)
{
    if (!snapshot_io_entry_exists(ctx->io, IDE8_ENTRY_XML)) return SNAPSHOT_OK;

    const bool user = !ctx->for_checkpoint && !snapshot_media_is_replay_load();
    st_IDE8_SNAP *s = g_new0(st_IDE8_SNAP, 1);
    const en_SNAPSHOT_RESULT res = parse(ctx->io, s);

    const bool took_lock = !device_state_lock_held();
    if (took_lock) device_state_lock();
    if (res == SNAPSHOT_OK) {
        g_ide8.selected = s->state.selected;
        g_ide8.regSECTOR_COUNT = s->state.regSECTOR_COUNT;
        g_ide8.regSECTOR = s->state.regSECTOR;
        g_ide8.regCYLINDER = s->state.regCYLINDER;
        g_ide8.regHEAD = s->state.regHEAD;
        g_ide8.regFEATURES = s->state.regFEATURES;
        for (int i = 0; i < IDE8_DRIVES_COUNT; i++) apply_drive(i, s, user);
    } else {
        for (int i = 0; i < IDE8_DRIVES_COUNT; i++) {
            if (!g_ide8.drive[i].fp) continue;
            if (user) notice_drive(i, s->path[i]);
            detach_drive(i);
        }
    }
    if (took_lock) device_state_unlock();

    for (int i = 0; i < IDE8_DRIVES_COUNT; i++) g_free(s->path[i]);
    g_free(s);
    return res;
}


void snap_ide8_register(void)
{
    snapshot_register_component("ide8",
                                SNAPSHOT_PRIORITY_DEVICE,
                                snap_ide8_save,
                                snap_ide8_load,
                                true);
}

#endif /* CFG_HWEXT_HAVE_IDE8 */
