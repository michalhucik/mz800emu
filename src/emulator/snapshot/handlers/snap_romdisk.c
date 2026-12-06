/**
 * @file snap_romdisk.c
 * @brief Snapshot handler: ROM Disk (romdisk.h) - stav, báze, ukazatel a informativní cesta obrazu.
 *
 * Ukládá se `devices/romdisk.xml`: `state` (en_ROMDISK_STATE), `base`
 * (0F8h / 0A8h), `pointer` (ukazatel čtení) a informativní `filepath`
 * s `image_size` a volba `mzf_loader` (plán R4; obraz MZF s naším
 * zavaděčem, chybí-li, volba se nemění). Obsah obrazu se neukládá: obraz je médium, vlastnost
 * hostitele (vzor snap_qdisk.c). Načtení obnoví stav, bázi a ukazatel pro
 * běh (romdisk_snapshot_apply(); s jinou volbou `mzf_loader` se obraz ze
 * souboru znovu sestaví); INI (`[ROMDISK]`) si drží volbu uživatele,
 * protože načtení prvky INI ROM disku nemění, a `[UNICARD] boot_srom` se
 * připne (snapshot_config_pin_ini_value()). Liší-li se cesta obrazu ve
 * snapshotu od zvoleného souboru, dostane uživatel řádek v souhrnné zprávě
 * médií (snapshot_media.h).
 *
 * ## Starší snapshot bez `devices/romdisk.xml` (plán R1)
 *
 * Starší verze ROM Disk neměly. Aby se starý snapshot choval jako dřív:
 * - karta se zavaděčem SROM (firmware s card_boot_loader podle `fw_id`
 *   v `devices/unicard.xml`) a `boot_srom` = 1 (chybějící prvek = 1, jak
 *   ho čte snap_unicard.c) dá stav UNICARD; dřív karta se zapnutou volbou
 *   podávala zavaděč na 0F8h a 0A8h;
 * - jinak stav DISCONNECTED: porty 0F8h až 0FAh dostane MZ-1R18 jako dřív.
 *   Typ ROM u MZ-1R18 ze staršího snapshotu běží beze změny (snap_ramdisk.c
 *   typ obnoví, en_RAMDISK_TYPE ho pro to zachovává).
 * Skrývání prázdné mechaniky A (`fdc_hide_empty`) převádí snap_unicard.c.
 */

#include "snapshot/snapshot_mgr.h"
#include "snapshot/snapshot_xml.h"
#include "snapshot/snapshot_config.h"
#include "snapshot/snapshot_media.h"

#if CFG_HWEXT_HAVE_ROMDISK

#include <stdio.h>
#include <string.h>
#include <glib.h>

#include "hw-generic/romdisk/romdisk.h"
#include "hw-generic/unicard/unicard.h"
#include "hw-generic/unicard/unicard_fw.h"
#include "baseui/baseui.h"
#include "i18n.h"


/**
 * @brief Zapíše stav ROM disku do `devices/romdisk.xml`.
 * @param ctx Snapshot kontext.
 * @return SNAPSHOT_OK, nebo chyba zápisu.
 */
static en_SNAPSHOT_RESULT snap_romdisk_save(st_SNAPSHOT_CONTEXT *ctx)
{
    snapshot_xml_writer_t *w = snapshot_xml_writer_new();
    snapshot_xml_write_header(w);
    snapshot_xml_open_element(w, "romdisk_state");
    snapshot_xml_write_uint(w, "state", (unsigned)g_romdisk.state);
    snapshot_xml_write_uint(w, "base", g_romdisk.base);
    snapshot_xml_write_uint(w, "pointer", g_romdisk.pointer);
    snapshot_xml_write_string(w, "filepath", g_romdisk.filepath ? g_romdisk.filepath : "");
    snapshot_xml_write_uint(w, "image_size", g_romdisk.image_size);
    snapshot_xml_write_uint(w, "mzf_loader", g_romdisk.mzf_loader ? 1u : 0u);
    snapshot_xml_close_element(w);
    char *xml = snapshot_xml_writer_finish(w);
    en_SNAPSHOT_RESULT res = snapshot_io_write_xml(ctx->io, "devices/romdisk.xml", xml);
    g_free(xml);
    return res;
}


/**
 * @brief Stav ROM disku ze staršího snapshotu (bez `devices/romdisk.xml`).
 * @param ctx Snapshot kontext.
 * @return ROMDISK_STATE_UNICARD nebo ROMDISK_STATE_DISCONNECTED (viz popis souboru).
 */
static unsigned snap_romdisk_legacy_state(st_SNAPSHOT_CONTEXT *ctx)
{
    if (!snapshot_io_entry_exists(ctx->io, "devices/unicard.xml")) return ROMDISK_STATE_DISCONNECTED;
    char *xml = NULL;
    if (snapshot_io_read_xml(ctx->io, "devices/unicard.xml", &xml) != SNAPSHOT_OK) return ROMDISK_STATE_DISCONNECTED;
    snapshot_xml_reader_t *r = snapshot_xml_reader_new(xml);
    g_free(xml);
    if (!r) return ROMDISK_STATE_DISCONNECTED;
    unsigned state = ROMDISK_STATE_DISCONNECTED;
    if (snapshot_xml_enter_element(r, "unicard_state")) {
        unsigned boot_srom = 1;
        char *fw_id = NULL;
        unsigned legacy = 0;
        const st_UNICARD_FW_DESC *fw = NULL;
        snapshot_xml_read_uint(r, "boot_srom", &boot_srom);
        if (snapshot_xml_read_string(r, "fw_id", &fw_id)) fw = unicard_fw_find(fw_id);
        else if (snapshot_xml_read_uint(r, "fw_emulated", &legacy)) fw = unicard_fw_find_legacy((int)legacy);
        g_free(fw_id);
        if (boot_srom && fw && fw->card_boot_loader) state = ROMDISK_STATE_UNICARD;
        snapshot_xml_leave_element(r);
    }
    snapshot_xml_reader_free(r);
    return state;
}


/**
 * @brief Načte stav ROM disku; obraz (médium) zůstává zvolený uživatelem.
 * @param ctx Snapshot kontext.
 * @return SNAPSHOT_OK (i bez entry = starší snapshot), nebo chyba čtení / XML.
 * @pre Vlákno emulátoru; registrace za "unicard" (romdisk nastaví i st_UNICARD.boot_srom).
 * @post Stav, báze a ukazatel podle snapshotu; `[UNICARD] boot_srom` v INI připnutý.
 */
static en_SNAPSHOT_RESULT snap_romdisk_load(st_SNAPSHOT_CONTEXT *ctx)
{
    const unsigned ini_boot_srom = (unsigned)unicard_get_boot_srom();
    unsigned state = ROMDISK_STATE_DISCONNECTED;
    unsigned base = ROMDISK_BASE_F8;
    unsigned pointer = 0;
    unsigned mzf_loader = 0;
    int have_loader = 0;
    char *fpath = NULL;
    bool have_path = false;

    if (!snapshot_io_entry_exists(ctx->io, "devices/romdisk.xml")) {
        state = snap_romdisk_legacy_state(ctx);
    } else {
        char *xml = NULL;
        en_SNAPSHOT_RESULT res = snapshot_io_read_xml(ctx->io, "devices/romdisk.xml", &xml);
        if (res != SNAPSHOT_OK) {
            SNAP_ERR("romdisk", "Cannot load devices/romdisk.xml");
            return res;
        }
        snapshot_xml_reader_t *r = snapshot_xml_reader_new(xml);
        g_free(xml);
        if (!r) {
            SNAP_ERR("romdisk", "Parse error in devices/romdisk.xml");
            return SNAPSHOT_ERR_XML_PARSE;
        }
        if (!snapshot_xml_enter_element(r, "romdisk_state")) {
            SNAP_ERR("romdisk", "Missing element romdisk_state");
            snapshot_xml_reader_free(r);
            return SNAPSHOT_ERR_XML_PARSE;
        }
        snapshot_xml_read_uint(r, "state", &state);
        snapshot_xml_read_uint(r, "base", &base);
        snapshot_xml_read_uint(r, "pointer", &pointer);
        have_path = snapshot_xml_read_string(r, "filepath", &fpath);
        /* plán R4: starší snapshot volbu nenese, pak se nemění */
        have_loader = snapshot_xml_read_uint(r, "mzf_loader", &mzf_loader) ? 1 : 0;
        snapshot_xml_leave_element(r);
        snapshot_xml_reader_free(r);
    }

    romdisk_snapshot_apply(state, base, pointer, have_loader ? (int)(mzf_loader ? 1 : 0) : -1);
    snapshot_config_pin_ini_value("UNICARD", "boot_srom", ini_boot_srom);

    /* Obraz je médium hostitele: rozdíl cesty jen ohlásit (vzor snap_qdisk.c) */
    if (have_path && fpath && (g_romdisk.state == ROMDISK_STATE_CONNECTED) && !snapshot_media_is_replay_load()
        && strcmp(fpath, g_romdisk.filepath ? g_romdisk.filepath : "") != 0) {
        char *was = NULL;
        char *now = NULL;
        snapshot_media_notice_names(fpath[0] ? fpath : NULL, (g_romdisk.filepath && g_romdisk.filepath[0]) ? g_romdisk.filepath : NULL,
                                    &was, &now);
        const char *empty_tr = baseui_translate(N_("empty"));
        char *line_en = g_strdup_printf("ROM Disk: %s (now: %s)", was ? was : "empty", now ? now : "empty");
        char *line_tr = g_strdup_printf(baseui_translate(N_("ROM Disk: %s (now: %s)")),
                                        was ? was : empty_tr, now ? now : empty_tr);
        snapshot_media_notice_add(line_en, line_tr);
        g_free(line_en);
        g_free(line_tr);
        g_free(was);
        g_free(now);
    }
    g_free(fpath);
    return SNAPSHOT_OK;
}


/** @brief Zaregistruje komponentu "romdisk" (volitelná, priorita zařízení; za "unicard"). */
void snap_romdisk_register(void)
{
    snapshot_register_component("romdisk",
                                SNAPSHOT_PRIORITY_DEVICE,
                                snap_romdisk_save,
                                snap_romdisk_load,
                                true);
}

#endif /* CFG_HWEXT_HAVE_ROMDISK */
