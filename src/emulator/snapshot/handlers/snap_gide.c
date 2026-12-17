/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file snap_gide.c
 * @brief Komponenta snapshotu "gide": stav karty GIDE (disky, hodiny, fáze slova).
 *
 * Položky `devices/gide.xml` (kořen `gide_state`) a `devices/gide_buf.bin` (sektorové
 * buffery obou disků, 2 x 512 B) se píší jen s připojenou kartou. Odpojená karta tak
 * nemění snapshot ani otisk: hash komponent se počítá z napsaných položek, ne ze jmen
 * komponent. Snapshot bez položky naopak znamená stroj bez karty a načtení ji odpojí.
 *
 * Ukládají se uložené hodnoty registrů, i u hodin: čtení přes gide_rtc_read() by posunulo
 * čas a dva otisky zastaveného stroje by se lišily. Zpětná volání hostitele (úložiště disků,
 * zdroj času) do snapshotu nepatří a načtení je nechává.
 *
 * Disky: snapshot žádný obraz neotvírá, disk pracuje nad tím, který je právě otevřený
 * (@ref en_GIDE_LOAD). Kapacita a ochrana proti zápisu jsou vždy podle otevřeného obrazu;
 * ochrana se ukládá jen proto, aby ji viděl otisk.
 *
 * Nečitelný nebo neplatný stav karty se odmítne celý. Komponenta je nepovinná, stroj tedy
 * běží dál s pamětí a procesorem ze snapshotu; disky se proto odpojí, aby program nepsal
 * do obrazů, ke kterým jeho paměť nepatří.
 *
 * Odpojí-li načtení uživateli disk nebo kartu, řekne to i souhrnná zpráva o médiích
 * (snapshot_media_notice_add_disconnected()); u checkpointu a záznamu vstupů ne.
 *
 * Připojení a základna platí jen pro běh, v INI zůstane volba uživatele
 * (snapshot_config_pin_ini_value()).
 *
 * Načtení mění cesty a otevřené obrazy pod device_state_lock(): menu karty a okno GIDE State
 * je čtou ve vlákně UI pod týmž zámkem.
 */

#include "snapshot/snapshot_mgr.h"
#include "snapshot/snapshot_xml.h"
#include "snapshot/snapshot_config.h"
#include "snapshot/snapshot_media.h"

#if CFG_HWEXT_HAVE_GIDE

#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <glib.h>

#include "baseui/baseui.h"
#include "device_request.h"
#include "hw-generic/gide/gide.h"
#include "i18n.h"

/** @brief Položka se stavem karty. */
#define GIDE_ENTRY_XML "devices/gide.xml"
/** @brief Položka se sektorovými buffery disků 0 a 1 za sebou. */
#define GIDE_ENTRY_BUF "devices/gide_buf.bin"

/** @brief Jak načtení zachází s disky; rozhoduje se jednou na začátku. */
typedef enum en_GIDE_LOAD {
    GIDE_LOAD_USER, /**< Snapshot uživatele: obraz musí být týž soubor, rozdělaný zápis se zahodí. */
    GIDE_LOAD_EXACT /**< Checkpoint nebo startovní snapshot záznamu vstupů: obrazy připravil ten, kdo
                     *   načítá, obnoví se i rozdělaný zápis a cesta se neporovnává. */
} en_GIDE_LOAD;

/** @brief Celočíselná položka struktury a její element XML. */
typedef struct st_GIDE_FIELD {
    const char *name; /**< Jméno elementu. */
    size_t offset;    /**< Pozice ve struktuře. */
    size_t size;      /**< Velikost v bajtech: 1, 2 nebo 4. */
    uint32_t max;     /**< Největší hodnota, kterou lze do položky uložit. */
} st_GIDE_FIELD;

/** @brief Položka @p member struktury @p type uložená pod jménem @p name, nejvýš @p max. */
#define FIELD(type, member, name, max) { name, offsetof(type, member), sizeof(((type *)0)->member), max }

/** @brief Položky společné celé kartě. */
static const st_GIDE_FIELD k_card_fields[] = {
    FIELD(st_GIDE_CARD, phase, "phase", 0xFF),
    FIELD(st_GIDE_CARD, latch_lo, "latch_lo", 0xFF),
    FIELD(st_GIDE_CARD, latch_hi, "latch_hi", 0xFF),
    FIELD(st_GIDE_CARD, ata.devctl, "devctl", 0xFF),
    FIELD(st_GIDE_CARD, ata.sel, "selected", 0xFF),
};

/** @brief Položky jednoho disku (bez bufferu). */
static const st_GIDE_FIELD k_unit_fields[] = {
    FIELD(st_GIDE_ATA_UNIT, total_sectors, "total_sectors", UINT32_MAX),
    FIELD(st_GIDE_ATA_UNIT, readonly, "readonly", 1),
    FIELD(st_GIDE_ATA_UNIT, error, "error", 0xFF),
    FIELD(st_GIDE_ATA_UNIT, features, "features", 0xFF),
    FIELD(st_GIDE_ATA_UNIT, count, "count", 0xFF),
    FIELD(st_GIDE_ATA_UNIT, sector, "sector", 0xFF),
    FIELD(st_GIDE_ATA_UNIT, cyl_lo, "cyl_lo", 0xFF),
    FIELD(st_GIDE_ATA_UNIT, cyl_hi, "cyl_hi", 0xFF),
    FIELD(st_GIDE_ATA_UNIT, devhead, "devhead", 0xFF),
    FIELD(st_GIDE_ATA_UNIT, status, "status", 0xFF),
    FIELD(st_GIDE_ATA_UNIT, cyls, "cyls", 0xFFFF),
    FIELD(st_GIDE_ATA_UNIT, heads, "heads", 0xFF),
    FIELD(st_GIDE_ATA_UNIT, spt, "spt", 0xFF),
    FIELD(st_GIDE_ATA_UNIT, xfer, "xfer", GIDE_XFER_OUT),
    FIELD(st_GIDE_ATA_UNIT, identify, "identify", 1),
    FIELD(st_GIDE_ATA_UNIT, remaining, "remaining", 0xFFFF),
    FIELD(st_GIDE_ATA_UNIT, lba, "lba", UINT32_MAX),
    FIELD(st_GIDE_ATA_UNIT, word_pos, "word_pos", 0xFFFF),
};

/** @brief Řídicí registry hodin; číslice a `last_now` se píší zvlášť. */
static const st_GIDE_FIELD k_rtc_fields[] = {
    FIELD(st_GIDE_RTC, cd, "reg_d", 0xFF),
    FIELD(st_GIDE_RTC, ce, "reg_e", 0xFF),
    FIELD(st_GIDE_RTC, cf, "reg_f", 0xFF),
};

/** @brief Snapshot rozebraný do paměti; do karty se přenese až po úplné kontrole. */
typedef struct st_GIDE_SNAP {
    unsigned base;           /**< Základna karty. */
    st_GIDE_CARD card;       /**< Stav karty; zpětná volání jsou NULL. */
    char *path[GIDE_UNITS];  /**< Cesty obrazů (vlastní struktura), NULL u chybějícího disku. */
} st_GIDE_SNAP;


/* ------------------------------------------------------------------ */
/* Uložení                                                             */
/* ------------------------------------------------------------------ */

/**
 * @brief Zapíše položky struktury jako elementy.
 * @param w      Výstup XML.
 * @param base   Struktura.
 * @param fields Popis položek.
 * @param count  Počet položek.
 */
static void write_fields(snapshot_xml_writer_t *w, const void *base, const st_GIDE_FIELD *fields, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        const uint8_t *p = (const uint8_t *)base + fields[i].offset;
        uint32_t v;
        if (fields[i].size == sizeof(uint8_t)) {
            v = *p;
        } else if (fields[i].size == sizeof(uint16_t)) {
            uint16_t v16;
            memcpy(&v16, p, sizeof(v16));
            v = v16;
        } else {
            memcpy(&v, p, sizeof(v));
        }
        snapshot_xml_write_uint(w, fields[i].name, v);
    }
}

/**
 * @brief Uloží stav připojené karty; odpojená nenapíše nic.
 *
 * Pro otisk (`ctx->for_hash`) se vynechají cesty obrazů: nejsou stavem stroje.
 * @param ctx Kontext uložení.
 * @return SNAPSHOT_OK, jinak chyba zápisu.
 * @note Emu vlákno v pauze nebo na hranici snímku; stav karty se nemění.
 */
static en_SNAPSHOT_RESULT snap_gide_save(st_SNAPSHOT_CONTEXT *ctx)
{
    if (!g_gide.connected) return SNAPSHOT_OK;
    const st_GIDE_CARD *c = &g_gide.card;

    snapshot_xml_writer_t *w = snapshot_xml_writer_new();
    snapshot_xml_write_header(w);
    snapshot_xml_open_element(w, "gide_state");
    snapshot_xml_write_uint(w, "base", g_gide.base);
    write_fields(w, c, k_card_fields, G_N_ELEMENTS(k_card_fields));

    for (int u = 0; u < GIDE_UNITS; u++) {
        char name[16];
        snprintf(name, sizeof(name), "drive_%d", u);
        snapshot_xml_open_element(w, name);
        if (!ctx->for_hash) {
            const char *path = gide_drive_open_path(u);
            snapshot_xml_write_string(w, "filepath", path ? path : "");
        }
        write_fields(w, &c->ata.unit[u], k_unit_fields, G_N_ELEMENTS(k_unit_fields));
        snapshot_xml_close_element(w);
    }

    snapshot_xml_open_element(w, "rtc");
    for (int i = 0; i < GIDE_RTC_DIGITS; i++) {
        char name[16];
        snprintf(name, sizeof(name), "digit_%d", i);
        snapshot_xml_write_uint(w, name, c->rtc.digit[i]);
    }
    write_fields(w, &c->rtc, k_rtc_fields, G_N_ELEMENTS(k_rtc_fields));
    char now[24];
    snprintf(now, sizeof(now), "%" G_GINT64_FORMAT, (gint64)c->rtc.last_now);
    snapshot_xml_write_string(w, "last_now", now);
    snapshot_xml_close_element(w); /* rtc */
    snapshot_xml_close_element(w); /* gide_state */

    char *xml = snapshot_xml_writer_finish(w);
    en_SNAPSHOT_RESULT res = snapshot_io_write_xml(ctx->io, GIDE_ENTRY_XML, xml);
    g_free(xml);
    if (res != SNAPSHOT_OK) return res;

    uint8_t buf[GIDE_UNITS * GIDE_SECTOR_SIZE];
    for (int u = 0; u < GIDE_UNITS; u++) memcpy(buf + u * GIDE_SECTOR_SIZE, c->ata.unit[u].buf, GIDE_SECTOR_SIZE);
    return snapshot_io_write_bin(ctx->io, GIDE_ENTRY_BUF, buf, sizeof(buf));
}


/* ------------------------------------------------------------------ */
/* Rozbor snapshotu                                                    */
/* ------------------------------------------------------------------ */

/**
 * @brief Přečte povinné nezáporné číslo; text musí být celý desítkové číslo v mezích.
 * @param r    Vstup XML na rodičovském elementu.
 * @param name Jméno elementu.
 * @param max  Největší povolená hodnota.
 * @param out  Výstup; mění se jen při úspěchu.
 * @return false = element chybí nebo jeho text nevyhovuje (vypíše se na stderr).
 */
static bool read_number(snapshot_xml_reader_t *r, const char *name, uint64_t max, uint32_t *out)
{
    char *text = NULL;
    guint64 v = 0;
    bool ok = snapshot_xml_read_string(r, name, &text) && text && g_ascii_string_to_unsigned(text, 10, 0, max, &v, NULL);
    if (ok) *out = (uint32_t)v;
    else SNAP_ERR("gide", "missing or invalid value of '%s' in " GIDE_ENTRY_XML, name);
    g_free(text);
    return ok;
}

/**
 * @brief Přečte položky struktury; opak write_fields().
 * @param r      Vstup XML na rodičovském elementu.
 * @param base   Struktura; při chybě může být vyplněná částečně.
 * @param fields Popis položek.
 * @param count  Počet položek.
 * @return false = některá položka chybí nebo nevyhovuje.
 */
static bool read_fields(snapshot_xml_reader_t *r, void *base, const st_GIDE_FIELD *fields, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        uint8_t *p = (uint8_t *)base + fields[i].offset;
        uint32_t v;
        if (!read_number(r, fields[i].name, fields[i].max, &v)) return false;
        if (fields[i].size == sizeof(uint8_t)) {
            *p = (uint8_t)v;
        } else if (fields[i].size == sizeof(uint16_t)) {
            uint16_t v16 = (uint16_t)v;
            memcpy(p, &v16, sizeof(v16));
        } else {
            memcpy(p, &v, sizeof(v));
        }
    }
    return true;
}

/**
 * @brief Přečte jeden disk (bez bufferu).
 * @param r    Vstup XML na elementu `gide_state`.
 * @param unit Disk.
 * @param s    Výstup; cestu uvolní volající.
 * @return false = chybějící nebo nevyhovující údaj.
 */
static bool read_drive(snapshot_xml_reader_t *r, int unit, st_GIDE_SNAP *s)
{
    char name[16];
    snprintf(name, sizeof(name), "drive_%d", unit);
    if (!snapshot_xml_enter_element(r, name)) {
        SNAP_ERR("gide", "missing element '%s' in " GIDE_ENTRY_XML, name);
        return false;
    }
    bool ok = read_fields(r, &s->card.ata.unit[unit], k_unit_fields, G_N_ELEMENTS(k_unit_fields));
    if (ok && s->card.ata.unit[unit].total_sectors != 0 && !snapshot_xml_read_string(r, "filepath", &s->path[unit])) {
        SNAP_ERR("gide", "missing image path of HDD%d in " GIDE_ENTRY_XML, unit);
        ok = false;
    }
    snapshot_xml_leave_element(r);
    return ok;
}

/**
 * @brief Přečte uložené registry hodin.
 * @param r   Vstup XML na elementu `gide_state`.
 * @param rtc Výstup.
 * @return false = chybějící nebo nevyhovující údaj.
 */
static bool read_rtc(snapshot_xml_reader_t *r, st_GIDE_RTC *rtc)
{
    if (!snapshot_xml_enter_element(r, "rtc")) {
        SNAP_ERR("gide", "missing element 'rtc' in " GIDE_ENTRY_XML);
        return false;
    }
    bool ok = read_fields(r, rtc, k_rtc_fields, G_N_ELEMENTS(k_rtc_fields));
    for (int i = 0; ok && i < GIDE_RTC_DIGITS; i++) {
        char name[16];
        uint32_t v;
        snprintf(name, sizeof(name), "digit_%d", i);
        ok = read_number(r, name, 0xFF, &v);
        if (ok) rtc->digit[i] = (uint8_t)v;
    }
    if (ok) {
        char *text = NULL;
        gint64 now = 0;
        ok = snapshot_xml_read_string(r, "last_now", &text) && text &&
             g_ascii_string_to_signed(text, 10, G_MININT64, G_MAXINT64, &now, NULL);
        if (ok) rtc->last_now = now;
        else SNAP_ERR("gide", "missing or invalid value of 'last_now' in " GIDE_ENTRY_XML);
        g_free(text);
    }
    snapshot_xml_leave_element(r);
    return ok;
}

/**
 * @brief Přečte obě položky snapshotu a zkontroluje je; stavu karty se nedotkne.
 * @param io Otevřený snapshot, který má položku GIDE_ENTRY_XML.
 * @param s  Výstup, předem vynulovaný; cesty uvolní volající i při chybě.
 * @return SNAPSHOT_OK; SNAPSHOT_ERR_XML_PARSE u chybějícího údaje, hodnoty mimo rozsah nebo
 *         stavu, do kterého se karta nemůže dostat; jinak chyba čtení položky.
 */
static en_SNAPSHOT_RESULT parse(snapshot_io_t *io, st_GIDE_SNAP *s)
{
    char *xml = NULL;
    en_SNAPSHOT_RESULT res = snapshot_io_read_xml(io, GIDE_ENTRY_XML, &xml);
    if (res != SNAPSHOT_OK) return res;
    snapshot_xml_reader_t *r = snapshot_xml_reader_new(xml);
    g_free(xml);
    if (!r) return SNAPSHOT_ERR_XML_PARSE;

    uint32_t base = 0;
    bool ok = snapshot_xml_enter_element(r, "gide_state") && read_number(r, "base", 0xFF, &base) &&
              read_fields(r, &s->card, k_card_fields, G_N_ELEMENTS(k_card_fields));
    for (int u = 0; ok && u < GIDE_UNITS; u++) ok = read_drive(r, u, s);
    ok = ok && read_rtc(r, &s->card.rtc);
    snapshot_xml_reader_free(r);
    if (!ok) return SNAPSHOT_ERR_XML_PARSE;

    if (!gide_base_is_allowed(base) || !gide_card_state_valid(&s->card)) {
        SNAP_ERR("gide", "inconsistent card state in " GIDE_ENTRY_XML);
        return SNAPSHOT_ERR_XML_PARSE;
    }
    s->base = base;

    uint8_t buf[GIDE_UNITS * GIDE_SECTOR_SIZE];
    res = snapshot_io_read_bin_into(io, GIDE_ENTRY_BUF, buf, sizeof(buf));
    if (res != SNAPSHOT_OK) return res;
    for (int u = 0; u < GIDE_UNITS; u++)
        memcpy(s->card.ata.unit[u].buf, buf + u * GIDE_SECTOR_SIZE, GIDE_SECTOR_SIZE);
    return SNAPSHOT_OK;
}


/* ------------------------------------------------------------------ */
/* Načtení                                                             */
/* ------------------------------------------------------------------ */

/**
 * @brief Je soubor ze snapshotu ten, který má disk právě otevřený?
 * @param img  Otevřený obraz.
 * @param path Cesta ze snapshotu.
 * @return true = stejná cesta, nebo tentýž soubor zapsaný jinak.
 */
static bool same_file(const st_GIDE_IMAGE *img, const char *path)
{
    if (strcmp(img->path, path) == 0) return true;
    st_FDC_FILEID id;
    fdc_fileid_init(&id, path);
    bool same = fdc_fileid_same(&img->id, &id);
    fdc_fileid_clear(&id);
    return same;
}

/**
 * @brief Přidá do zprávy o médiích řádek o disku, který po načtení v kartě nebude.
 * @param unit      Disk.
 * @param snap_path Cesta ze snapshotu, NULL = disk v něm nebyl nebo se nepřečetla.
 * @pre Obraz, který se odpojí, je ještě otevřený.
 */
static void notice_drive(int unit, const char *snap_path)
{
    const char *empty_tr = baseui_translate(N_("empty"));
    char *was, *now, *line_en, *line_tr;
    snapshot_media_notice_names(snap_path, gide_drive_open_path(unit), &was, &now);
    if (now) {
        line_en = g_strdup_printf("GIDE HDD%d: %s (%s was disconnected)", unit, was ? was : "empty", now);
        line_tr = g_strdup_printf(baseui_translate(N_("GIDE HDD%d: %s (%s was disconnected)")), unit,
                                  was ? was : empty_tr, now);
        snapshot_media_notice_add_disconnected(line_en, line_tr);
    } else {
        line_en = g_strdup_printf("GIDE HDD%d: %s (now: %s)", unit, was ? was : "empty", "empty");
        line_tr = g_strdup_printf(baseui_translate(N_("GIDE HDD%d: %s (now: %s)")), unit, was ? was : empty_tr,
                                  empty_tr);
        snapshot_media_notice_add(line_en, line_tr);
    }
    g_free(line_en);
    g_free(line_tr);
    g_free(was);
    g_free(now);
}

/**
 * @brief Rozhodne, zda disk ze snapshotu může pracovat nad právě otevřeným obrazem.
 *
 * Když nemůže, obraz se zavře (cesta v INI zůstane, uživatel ho může znovu vložit) a vypíše
 * se varování. Disk, který ve snapshotu nebyl, se zavře bez varování. Načtení uživatelem
 * obojí přidá do zprávy o médiích.
 * @param unit Disk.
 * @param s    Rozebraný snapshot.
 * @param mode Způsob načtení.
 * @return true = stav disku se má obnovit; false = disk v kartě nebude.
 * @post Při false nemá disk otevřený obraz.
 */
static bool keep_drive(int unit, const st_GIDE_SNAP *s, en_GIDE_LOAD mode)
{
    const st_GIDE_IMAGE *img = &g_gide.drive[unit].img;
    const uint32_t sectors = s->card.ata.unit[unit].total_sectors;
    const char *why = NULL;
    if (sectors != 0) {
        if (!img->fp) why = "its disk image is not open";
        else if (img->sectors != sectors) why = "the open disk image has a different size";
        else if (mode == GIDE_LOAD_USER && !same_file(img, s->path[unit])) why = "another disk image is open";
        else return true;
        SNAP_WARN("gide", "HDD%d was '%s' in the snapshot, but %s; the disk stays disconnected", unit, s->path[unit],
                  why);
    }
    if (mode == GIDE_LOAD_USER && (sectors != 0 || img->fp)) notice_drive(unit, s->path[unit]);
    gide_drive_close(unit);
    return false;
}

/**
 * @brief Snapshot bez karty: odpojí ji, zavře obrazy a vrátí základnu zvolenou uživatelem.
 *
 * Základnu mohl změnit dřívější snapshot; uživatel by pak kartu připojil jinam, než má v INI.
 * @param mode Způsob načtení; jen uživateli se odpojení ohlásí.
 * @pre Pod device_state_lock().
 * @post Karta i obrazy (i ty, které zůstaly otevřené v odpojené kartě) jsou odpojené, v INI
 *       zůstávají volby uživatele.
 */
static void load_without_card(en_GIDE_LOAD mode)
{
    const unsigned ini_connected = g_gide.connected;
    if (mode == GIDE_LOAD_USER) {
        if (g_gide.connected)
            snapshot_media_notice_add_disconnected(
                "GIDE card: not connected in the snapshot, it was disconnected",
                baseui_translate(N_("GIDE card: not connected in the snapshot, it was disconnected")));
        for (int u = 0; u < GIDE_UNITS; u++)
            if (g_gide.drive[u].img.fp) notice_drive(u, NULL);
    }
    gide_set_connected(false);
    gide_set_base(snapshot_config_user_value("GIDE", "base", g_gide.base));
    snapshot_config_pin_ini_value("GIDE", "connected", ini_connected);
    snapshot_config_pin_ini_value("GIDE", "base", g_gide.base); /* zruší připnutí dřívějšího snapshotu */
}

/**
 * @brief Načte stav karty pod zámkem, který drží snap_gide_load(); bez položky ve snapshotu kartu odpojí.
 *
 * Snapshot se nejdřív celý rozebere a zkontroluje. Při chybě se z něj nepřevezme nic a v obou
 * způsobech načtení se zavřou obrazy obou disků (viz úvod souboru), rozdělaný zápis se zahodí;
 * uživateli to ohlásí zpráva o médiích. Karta zůstane, jak byla připojená, INI se nemění
 * a disky jde znovu vložit.
 * @param ctx Kontext načtení.
 * @return SNAPSHOT_OK (i s diskem, který nešlo obnovit), jinak chyba z parse().
 * @pre Emu vlákno v pauze pod device_state_lock().
 * @post Připojení a základna podle snapshotu platí jen pro běh. Disk bez vhodného obrazu
 *       v kartě chybí, ostatní části karty jsou obnovené. Po chybě nemá otevřený obraz žádný
 *       disk. Zpětná volání karty se nezmění.
 */
static en_SNAPSHOT_RESULT load_locked(st_SNAPSHOT_CONTEXT *ctx)
{
    const en_GIDE_LOAD mode =
        (ctx->for_checkpoint || snapshot_media_is_replay_load()) ? GIDE_LOAD_EXACT : GIDE_LOAD_USER;
    const unsigned ini_connected = g_gide.connected;
    const unsigned ini_base = g_gide.base;

    if (!snapshot_io_entry_exists(ctx->io, GIDE_ENTRY_XML)) {
        load_without_card(mode);
        return SNAPSHOT_OK;
    }

    st_GIDE_SNAP *s = g_new0(st_GIDE_SNAP, 1);
    en_SNAPSHOT_RESULT res = parse(ctx->io, s);
    if (res == SNAPSHOT_OK) {
        /* Zavření obrazu vypíná a zapíná připojenou kartu, musí tedy předcházet obnově registrů. */
        bool keep[GIDE_UNITS];
        for (int u = 0; u < GIDE_UNITS; u++) keep[u] = keep_drive(u, s, mode);
        gide_set_connected_runtime(true, s->base);

        st_GIDE_CARD *live = &g_gide.card;
        for (int u = 0; u < GIDE_UNITS; u++) {
            if (!keep[u]) continue;
            const bool readonly = live->ata.unit[u].readonly; /* podle otevřeného obrazu */
            live->ata.unit[u] = s->card.ata.unit[u];
            live->ata.unit[u].readonly = readonly;
            if (live->ata.unit[u].xfer == GIDE_XFER_OUT && (mode == GIDE_LOAD_USER || readonly))
                gide_ata_abort_transfer(&live->ata, u);
        }
        live->ata.devctl = s->card.ata.devctl;
        live->ata.sel = s->card.ata.sel;
        s->card.rtc.now = live->rtc.now;
        s->card.rtc.user = live->rtc.user;
        live->rtc = s->card.rtc;
        live->phase = s->card.phase;
        live->latch_lo = s->card.latch_lo;
        live->latch_hi = s->card.latch_hi;

        snapshot_config_pin_ini_value("GIDE", "connected", ini_connected);
        snapshot_config_pin_ini_value("GIDE", "base", ini_base);
    } else {
        for (int u = 0; u < GIDE_UNITS; u++) {
            if (mode == GIDE_LOAD_USER && g_gide.drive[u].img.fp) notice_drive(u, s->path[u]);
            gide_drive_close(u);
        }
    }
    for (int u = 0; u < GIDE_UNITS; u++) g_free(s->path[u]);
    g_free(s);
    return res;
}

/**
 * @brief Načte stav karty (load_locked()) pod zámkem stavu zařízení.
 * @param ctx Kontext načtení.
 * @return Výsledek load_locked().
 * @pre Emu vlákno v pauze.
 * @post Zámek je, jak byl: drží-li ho volající, nechá se mu, jinak se uvolní.
 */
static en_SNAPSHOT_RESULT snap_gide_load(st_SNAPSHOT_CONTEXT *ctx)
{
    const bool took_lock = !device_state_lock_held();
    if (took_lock) device_state_lock();
    const en_SNAPSHOT_RESULT res = load_locked(ctx);
    if (took_lock) device_state_unlock();
    return res;
}

void snap_gide_register(void)
{
    snapshot_register_component("gide", SNAPSHOT_PRIORITY_DEVICE, snap_gide_save, snap_gide_load, true);
}

#endif /* CFG_HWEXT_HAVE_GIDE */
