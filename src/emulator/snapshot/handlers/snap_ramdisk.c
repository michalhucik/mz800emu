/**
 * @file snap_ramdisk.c
 * @brief Snapshot handler: RAM disk — uložení a načtení stavu RAM disku (STD + Pezik)
 *
 * Připojení, typ, velikost a portmask ramdisků jsou stav stroje: snapshot
 * je obnoví pro běh, INI ([RAMDISK] mr1r18_*, pezik_*_pluged, _portmask)
 * si drží volbu uživatele (snapshot_config_pin_ini_value). Příznak
 * backuped (záloha Pezik ramdisku do souboru hosta) je uživatelská
 * preference: ukládá se kvůli starším verzím, při načtení se ignoruje.
 * Po načtení se buffery přizpůsobí obnovenému připojení a velikosti
 * (ramdisk_fit_buffers_after_load), protože jsou alokované podle INI.
 *
 * MZ-1R18 má dvě média (ramdisk.h st_RAMDISKSTD, E23): uživatelské
 * a overlay karty Unicard. Element `std` nese vždy uživatelské médium
 * (`connected`, `type`, `size`) a adresu portů (`offset`, `bank`), obsah
 * `devices/ramdisk_std.bin` je obsah uživatelského média typu STD. Navíc
 * `overlay` (1 = při uložení byl připojený overlay karty), `overlay_path`
 * (jeho obraz) a `detach_pending` (odpojení overlay čekalo na odložený
 * zápis, E23 N09). Snapshot obrazu karty tak geometrii ani zálohu
 * uživatelského média nezmění (N07), ať je overlay v cílové relaci
 * připojený, nebo ne. Starší snapshot bez `overlay` s položkou
 * `devices/ramdisk_ext.xml` (vývojová větev před E23) měl v `std` geometrii
 * overlay: připojení, typ, velikost ani obsah STD se z něj nepřebírají.
 * Starší snapshot bez `overlay` a bez té položky (master, nebo vývojová
 * větev s include_ramdisk = 0) se čte jako uživatelské médium
 * [u vývojové větve s připojeným overlay a include_ramdisk = 0 to nejde
 * rozlišit].
 *
 * Overlay karty (ramdisk_std_attach_external()) má v paměti i bloky, které
 * ještě nejsou na SD: s include_ramdisk (vždy u checkpointů historie
 * a záznamu) se uloží element `ext` (cesta, odpočet zápisu, stránka
 * v bufferu karty 0.26 `page`), paměť `devices/ramdisk_ext.bin` a bitmapa
 * změněných bloků `devices/ramdisk_ext_dirty.bin`. Při načtení se obnoví,
 * jen když je připojený overlay téhož obrazu (ramdisk_std_ext_restore());
 * jinak se overlay nemění. Připojení a geometrii overlay snapshot nemění,
 * určuje je karta v cílové relaci.
 *
 * Prvek `backup_detached` v `std` (E23b B1): 1 = záloha uživatele byla při
 * uložení odpojená od souboru. Načtení ji odpojí, když ho snapshot nese,
 * nebo když se připojení, typ či velikost uživatelského média ze snapshotu
 * liší od nastavení, se kterým je záloha svázaná (ramdisk_std_load_backup_binding();
 * starší snapshot bez prvku jen porovnáním). Pak se do zálohy nezapisuje,
 * dokud uživatel nastavení výslovně nezmění.
 *
 * Totéž platí pro Peziky (E25 P-M): prvek `backup_detached` v `pezik_N`
 * a porovnání připojení se svázaným (ramdisk_pezik_load_backup_binding());
 * bez toho by Pezik se zálohou, který snapshot připojil a cíl ho měl
 * odpojený, přepsal při ukončení zálohu pamětí FFh.
 *
 * Handler zapisuje připojení, typ, velikost a masku portů přímo (mimo
 * přechodové funkce). Vzájemné vyloučení Peziku 0E8h s MZ-1R18 a overlay
 * a jeden zapisovatel na soubor obnoví krok smíření po všech handlerech
 * (ramdisk_after_snapshot_load(), snapshot_mgr.c, E25 P1).
 *
 * Každé načtení (i bez položky RAM disku) nastaví čekající odpojení
 * overlay podle snapshotu (ramdisk_std_load_pending_detach()): čekání
 * z doby před načtením se zruší (E22), čekání ze snapshotu se obnoví jen
 * nad overlay téhož obrazu (N09).
 */

#include "snapshot/snapshot_mgr.h"
#include "snapshot/snapshot_xml.h"
#include "snapshot/snapshot_config.h"

#if CFG_HWEXT_HAVE_RAMDISK

#include <stdio.h>
#include <string.h>
#include <glib.h>

#include "hw-generic/ramdisk/ramdisk.h"
#include "snapshot/snapshot.h"


static en_SNAPSHOT_RESULT snap_ramdisk_save(st_SNAPSHOT_CONTEXT *ctx)
{
    snapshot_xml_writer_t *w = snapshot_xml_writer_new();
    snapshot_xml_write_header(w);

    snapshot_xml_open_element(w, "ramdisk_state");

    /* STD ramdisk */
    snapshot_xml_open_element(w, "std");
    /* uživatelské médium (ne overlay karty, E23) a adresa portů */
    snapshot_xml_write_uint(w, "connected", g_ramdisk.std.user.connected);
    snapshot_xml_write_int(w, "type", (int)g_ramdisk.std.user.type);
    snapshot_xml_write_int(w, "size", (int)g_ramdisk.std.user.size);
    snapshot_xml_write_hex16(w, "offset", g_ramdisk.std.offset);
    snapshot_xml_write_hex8(w, "bank", g_ramdisk.std.bank);
    /* overlay karty: jen popis (obsah v devices/ramdisk_ext.*) */
    snapshot_xml_write_uint(w, "overlay", g_ramdisk.std.ext_filepath ? 1u : 0u);
    if (g_ramdisk.std.ext_filepath) {
        snapshot_xml_write_string(w, "overlay_path", g_ramdisk.std.ext_filepath);
    }
    snapshot_xml_write_uint(w, "detach_pending", (unsigned)ramdisk_std_detach_pending());
    /* záloha uživatele odpojená od souboru (E23b B1) */
    snapshot_xml_write_uint(w, "backup_detached", g_ramdisk.std.backup_detached ? 1u : 0u);
    snapshot_xml_close_element(w); /* std */

    /* Pezik ramdisk — oba kanály */
    for (int i = 0; i < 2; i++) {
        char elem_name[16];
        snprintf(elem_name, sizeof(elem_name), "pezik_%d", i);
        snapshot_xml_open_element(w, elem_name);
        snapshot_xml_write_uint(w, "connected", g_ramdisk.pezik[i].connected);
        snapshot_xml_write_hex16(w, "latch", g_ramdisk.pezik[i].latch);
        snapshot_xml_write_uint(w, "portmask", g_ramdisk.pezik[i].portmask);
        snapshot_xml_write_uint(w, "backuped", g_ramdisk.pezik[i].backuped);
        snapshot_xml_write_uint(w, "backup_detached", g_ramdisk.pezik[i].backup_detached ? 1 : 0);
        snapshot_xml_close_element(w); /* pezik_N */
    }

    snapshot_xml_close_element(w); /* ramdisk_state */

    char *xml = snapshot_xml_writer_finish(w);
    en_SNAPSHOT_RESULT res = snapshot_io_write_xml(ctx->io, "devices/ramdisk.xml", xml);
    g_free(xml);
    if (res != SNAPSHOT_OK) return res;

    /* Uložení obsahu uživatelského média typu STD (pouze volatile a pokud
     * je zapnuto v nastavení); i pod overlay karty */
    const st_RAMDISKMEDIUM *u = &g_ramdisk.std.user;
    if (u->connected && u->type == RAMDISK_TYPE_STD
        && g_snapshot_settings.include_ramdisk && u->memory != NULL) {
        size_t mem_size = ((size_t)u->size + 1) * 0x10000;
        res = snapshot_io_write_bin(ctx->io, "devices/ramdisk_std.bin",
                                    u->memory, mem_size);
        if (res != SNAPSHOT_OK) return res;
    }

    /* Obraz připojený kartou: paměť s bloky, které ještě nejsou na SD */
    size_t ext_len = 0, dirty_len = 0;
    unsigned ext_timeout = 0;
    int ext_flushing = 0;
    size_t ext_page = 0;
    const uint8_t *dirty = ramdisk_std_ext_state(&ext_len, &dirty_len, &ext_timeout, &ext_flushing, &ext_page);
    if (dirty && g_snapshot_settings.include_ramdisk) {
        w = snapshot_xml_writer_new();
        snapshot_xml_write_header(w);
        snapshot_xml_open_element(w, "ramdisk_ext");
        snapshot_xml_write_string(w, "path", g_ramdisk.std.ext_filepath);
        snapshot_xml_write_uint(w, "timeout", ext_timeout);
        snapshot_xml_write_uint(w, "flushing", (unsigned)ext_flushing);
        snapshot_xml_write_uint(w, "page", (unsigned)ext_page);
        snapshot_xml_close_element(w);
        xml = snapshot_xml_writer_finish(w);
        res = snapshot_io_write_xml(ctx->io, "devices/ramdisk_ext.xml", xml);
        g_free(xml);
        if (res != SNAPSHOT_OK) return res;
        res = snapshot_io_write_bin(ctx->io, "devices/ramdisk_ext.bin", g_ramdisk.std.ext.memory, ext_len);
        if (res != SNAPSHOT_OK) return res;
        res = snapshot_io_write_bin(ctx->io, "devices/ramdisk_ext_dirty.bin", dirty, dirty_len);
        if (res != SNAPSHOT_OK) return res;
    }

    return SNAPSHOT_OK;
}


/**
 * @brief Načte paměť obrazu připojeného kartou (položky `devices/ramdisk_ext.*`), když ve snapshotu je.
 * @param ctx Kontext snapshotu.
 * @post Obraz obnovený jen při shodě s připojeným obrazem; jinak varování
 *       a paměť obrazu beze změny. Chyba se nehlásí jako chyba načtení
 *       (ostatní stav je platný).
 */
static void snap_ramdisk_load_ext(st_SNAPSHOT_CONTEXT *ctx)
{
    if (!snapshot_io_entry_exists(ctx->io, "devices/ramdisk_ext.xml")) return;
    char *xml = NULL;
    if (snapshot_io_read_xml(ctx->io, "devices/ramdisk_ext.xml", &xml) != SNAPSHOT_OK) return;
    snapshot_xml_reader_t *r = snapshot_xml_reader_new(xml);
    g_free(xml);
    if (!r) return;
    char *path = NULL;
    unsigned timeout = 0, flushing = 0, page_u = 0;
    long page = -1;   /* starší snapshot bez stránky karty 0.26 */
    if (snapshot_xml_enter_element(r, "ramdisk_ext")) {
        if (!snapshot_xml_read_string(r, "path", &path)) path = NULL;
        snapshot_xml_read_uint(r, "timeout", &timeout);
        snapshot_xml_read_uint(r, "flushing", &flushing);
        if (snapshot_xml_read_uint(r, "page", &page_u)) page = (long)page_u;
        snapshot_xml_leave_element(r);
    }
    snapshot_xml_reader_free(r);

    uint8_t *mem = NULL, *dirty = NULL;
    size_t mem_len = 0, dirty_len = 0;
    int ok = path
        && snapshot_io_read_bin(ctx->io, "devices/ramdisk_ext.bin", &mem, &mem_len) == SNAPSHOT_OK
        && snapshot_io_read_bin(ctx->io, "devices/ramdisk_ext_dirty.bin", &dirty, &dirty_len) == SNAPSHOT_OK
        && ramdisk_std_ext_restore(path, mem, mem_len, dirty, dirty_len, timeout, (int)flushing, page);
    if (!ok) {
        SNAP_WARN("ramdisk", "Unicard RAM disk image content not restored (different or missing image)");
    }
    g_free(mem);
    g_free(dirty);
    g_free(path);
}


/**
 * @brief Načte stav RAM disků z položky `devices/ramdisk.xml` (a obsah z binárních položek).
 * @param ctx Kontext snapshotu.
 * @return SNAPSHOT_OK (i bez položky); chyba čtení položky nebo SNAPSHOT_ERR_XML_PARSE.
 * @post Velikost uživatelského média MZ-1R18 je 0 až RAMDISK_SIZE_16M
 *       (hodnota mimo rozsah se nepřevezme), buffer jí odpovídá a banka je
 *       omezená na aktivní médium (ramdisk_fit_buffers_after_load()).
 */
static en_SNAPSHOT_RESULT snap_ramdisk_load(st_SNAPSHOT_CONTEXT *ctx)
{
    /* čekající odpojení overlay (R07) patří stavu před načtením (E22);
     * snapshot s ním ho nastaví níž */
    ramdisk_std_load_pending_detach(0, NULL);

    /* Ramdisk entry je volitelný */
    if (!snapshot_io_entry_exists(ctx->io, "devices/ramdisk.xml")) {
        return SNAPSHOT_OK;
    }

    char *xml = NULL;
    en_SNAPSHOT_RESULT res = snapshot_io_read_xml(ctx->io, "devices/ramdisk.xml", &xml);
    if (res != SNAPSHOT_OK) {
        SNAP_ERR("ramdisk", "Cannot load devices/ramdisk.xml");
        return res;
    }

    snapshot_xml_reader_t *r = snapshot_xml_reader_new(xml);
    g_free(xml);

    if (!r) {
        SNAP_ERR("ramdisk", "Parse error in devices/ramdisk.xml");
        return SNAPSHOT_ERR_XML_PARSE;
    }

    if (!snapshot_xml_enter_element(r, "ramdisk_state")) {
        SNAP_ERR("ramdisk", "Missing element ramdisk_state");
        snapshot_xml_reader_free(r);
        return SNAPSHOT_ERR_XML_PARSE;
    }

    /* Velikost, podle které je buffer uživatelského média alokovaný (před
     * přepisem ze snapshotu), pro ramdisk_fit_buffers_after_load(). */
    en_RAMDISK_BANKMASK std_alloc_size = g_ramdisk.std.user.size;
    /* Starší snapshot (bez `overlay`) s položkou overlay měl v `std`
     * geometrii overlay, ne uživatelského média: tu nepřebírat (N07). */
    int legacy_overlay = 0;
    unsigned snap_pending = 0;
    char *snap_overlay_path = NULL;
    /* -1 = starší snapshot bez prvku backup_detached (E23b B1) */
    int snap_backup_detached = -1;
    /* totéž pro Peziky (E25 P-M), index RAMDISK_PEZIK_* */
    int snap_pezik_detached[2] = { -1, -1 };

    /* STD ramdisk */
    if (snapshot_xml_enter_element(r, "std")) {
        int ival;
        uint16_t hval16;
        uint8_t hval8;
        unsigned overlay = 0;

        if (!snapshot_xml_read_uint(r, "overlay", &overlay)) {
            legacy_overlay = snapshot_io_entry_exists(ctx->io, "devices/ramdisk_ext.xml");
        }
        if (!legacy_overlay) {
            /* uživatelské médium: connected, type a size jen pro běh - INI
             * hodnoty se připnou (jako u ostatních zařízení) */
            st_RAMDISKMEDIUM *u = &g_ramdisk.std.user;
            unsigned ini_connected = u->connected;
            unsigned ini_type = (unsigned)u->type;
            unsigned ini_size = (unsigned)u->size;
            snapshot_xml_read_uint(r, "connected", &u->connected);
            if (snapshot_xml_read_int(r, "type", &ival)) u->type = (en_RAMDISK_TYPE)ival;
            /* size je maska čísla banky (největší RAMDISK_SIZE_16M = 0FFh) a z ní
             * se počítá délka bufferu, (size + 1) * 64 KB. Záporná hodnota
             * z poškozeného snapshotu dá délku 0 (nebo přetečení), ale banku
             * do 0FFh: přístup mimo buffer. Hodnota mimo 0 až 0FFh se proto
             * nepřevezme a zůstane velikost z nastavení. */
            if (snapshot_xml_read_int(r, "size", &ival)) {
                if (ival >= 0 && ival <= (int)RAMDISK_SIZE_16M) u->size = (en_RAMDISK_BANKMASK)ival;
                else SNAP_WARN("ramdisk", "RAM disk size %d out of range, keeping the configured size", ival);
            }
            snapshot_config_pin_ini_value("RAMDISK", "mr1r18_pluged", ini_connected);
            snapshot_config_pin_ini_value("RAMDISK", "mr1r18_type", ini_type);
            snapshot_config_pin_ini_value("RAMDISK", "mr1r18_size", ini_size);
        }
        if (snapshot_xml_read_hex16(r, "offset", &hval16)) g_ramdisk.std.offset = hval16;
        /* banka se omezí na aktivní médium v ramdisk_fit_buffers_after_load() */
        if (snapshot_xml_read_hex8(r, "bank", &hval8)) g_ramdisk.std.bank = hval8;
        snapshot_xml_read_uint(r, "detach_pending", &snap_pending);
        unsigned bdet = 0;
        if (snapshot_xml_read_uint(r, "backup_detached", &bdet)) snap_backup_detached = bdet ? 1 : 0;
        if (!snapshot_xml_read_string(r, "overlay_path", &snap_overlay_path)) snap_overlay_path = NULL;

        snapshot_xml_leave_element(r); /* std */
    }

    /* Pezik ramdisk — oba kanály */
    for (int i = 0; i < 2; i++) {
        char elem_name[16];
        snprintf(elem_name, sizeof(elem_name), "pezik_%d", i);

        if (snapshot_xml_enter_element(r, elem_name)) {
            uint16_t hval16;

            /* connected a portmask jen pro běh (INI se připne), backuped
             * záměrně nečteme (uživatelská preference). Index pole odpovídá
             * RAMDISK_PEZIK_68 / RAMDISK_PEZIK_E8. */
            const char *key_conn = (i == RAMDISK_PEZIK_E8) ? "pezik_e8_pluged" : "pezik_68_pluged";
            const char *key_mask = (i == RAMDISK_PEZIK_E8) ? "pezik_e8_portmask" : "pezik_68_portmask";
            unsigned ini_connected = g_ramdisk.pezik[i].connected;
            unsigned ini_portmask = g_ramdisk.pezik[i].portmask;
            snapshot_xml_read_uint(r, "connected", &g_ramdisk.pezik[i].connected);
            if (snapshot_xml_read_hex16(r, "latch", &hval16)) g_ramdisk.pezik[i].latch = hval16;
            snapshot_xml_read_uint(r, "portmask", &g_ramdisk.pezik[i].portmask);
            unsigned pdet = 0;
            if (snapshot_xml_read_uint(r, "backup_detached", &pdet)) snap_pezik_detached[i] = pdet ? 1 : 0;
            snapshot_config_pin_ini_value("RAMDISK", key_conn, ini_connected);
            snapshot_config_pin_ini_value("RAMDISK", key_mask, ini_portmask);

            snapshot_xml_leave_element(r); /* pezik_N */
        }
    }

    snapshot_xml_leave_element(r); /* ramdisk_state */
    snapshot_xml_reader_free(r);

    /* connected/size ze snapshotu se můžou lišit od konfigurace, podle
     * které jsou buffery alokované: bez přizpůsobení by obsah i přístupy
     * CPU šly mimo buffer (větší size) nebo na NULL (připojení bez bufferu). */
    ramdisk_fit_buffers_after_load(std_alloc_size);

    /* Načtení obsahu uživatelského média typu STD (pokud binární soubor
     * existuje); do overlay karty nikdy (patří souboru na SD, R03a) */
    const st_RAMDISKMEDIUM *u = &g_ramdisk.std.user;
    if (!legacy_overlay && u->connected && u->memory != NULL
        && snapshot_io_entry_exists(ctx->io, "devices/ramdisk_std.bin")) {
        size_t mem_size = ((size_t)u->size + 1) * 0x10000;
        res = snapshot_io_read_bin_into(ctx->io, "devices/ramdisk_std.bin",
                                        u->memory, mem_size);
        if (res != SNAPSHOT_OK) {
            SNAP_WARN("ramdisk", "Cannot load devices/ramdisk_std.bin");
        }
    }

    /* jiný stav uživatelského média než svázané nastavení: záloha se do
     * výslovné změny nezapisuje (E23b B1) */
    ramdisk_std_load_backup_binding(snap_backup_detached);
    /* Pezik se zálohou (E25 P-M): připojení ze snapshotu jiné než svázané
     * = do zálohy se nezapisuje (jinak by ji přepsala paměť FFh) */
    for (int i = 0; i < 2; i++) ramdisk_pezik_load_backup_binding(i, snap_pezik_detached[i]);

    snap_ramdisk_load_ext(ctx);

    /* odpojení overlay, které čekalo při uložení (N09): jen nad overlay
     * téhož obrazu */
    ramdisk_std_load_pending_detach((int)snap_pending, snap_overlay_path);
    g_free(snap_overlay_path);

    return SNAPSHOT_OK;
}


void snap_ramdisk_register(void)
{
    snapshot_register_component("ramdisk",
                                SNAPSHOT_PRIORITY_DEVICE,
                                snap_ramdisk_save,
                                snap_ramdisk_load,
                                true);
}

#endif /* CFG_HWEXT_HAVE_RAMDISK */
