/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file gide_window.cpp
 * @brief Debugger: okno stavu karty GIDE (GIDE State).
 *
 * Živý pohled na kartu, obnovovaný každý snímek:
 *   - pruh karty: připojení, základna, vybraný disk, fáze bajtů datového portu, oba záchytné
 *     registry a Device Control;
 *   - pásy registrů Status a Error obou disků vedle sebe;
 *   - porovnávací tabulka Master / Slave: obraz, ochrana, kapacita, geometrie, registry
 *     a rozpracovaný přenos;
 *   - hodiny: datum, čas a řídicí bity.
 *
 * Bez vedlejších účinků: kreslí se kopie @ref st_GIDE_VIEW. Hodnota, která se změnila po
 * klidu, je UI_CHANGE_HOLD_S jantarová. Jméno pole struktury je v bublině.
 */

#include "ui-imgui/uikit/ui_chip.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"
#include "main.h"
#include "libs/imgui/imgui.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "i18n.h"

#include "mzarch/mzarch_config.h"

#include "ui-imgui/debugger/chip_window_helpers.h"
#include "ui-imgui/debugger/gide_window.h"

#if CFG_HWEXT_HAVE_GIDE

extern "C" {
#include "device_request.h"
}

/** @brief Logická šířka okna GIDE State. */
#define GIDE_WINDOW_W 960.0f
/** @brief Průhlednost pásů disku, který na sběrnici není. */
#define GIDE_MISSING_ALPHA 0.6f

/** @brief Řádky porovnávací tabulky, které mají paměť zvýraznění změny. */
enum en_GIDE_ROW {
    GIDE_ROW_STATE = 0,  /**< State */
    GIDE_ROW_PROTECTION, /**< Read-only */
    GIDE_ROW_TOTAL,      /**< Total sectors */
    GIDE_ROW_GEOMETRY,   /**< Geometry C/H/S */
    GIDE_ROW_FEATURES,   /**< Features */
    GIDE_ROW_COUNT_REG,  /**< Sector count */
    GIDE_ROW_SECTOR,     /**< Sector number */
    GIDE_ROW_CYLINDER,   /**< Cylinder */
    GIDE_ROW_DEVHEAD,    /**< Drive / head */
    GIDE_ROW_ADDRESSING, /**< Addressing */
    GIDE_ROW_CMD,        /**< Last command */
    GIDE_ROW_XFER,       /**< Transfer */
    GIDE_ROW_LBA,        /**< Current LBA */
    GIDE_ROW_POS,        /**< Position in sector */
    GIDE_ROW_REMAINING,  /**< Sectors remaining */
    GIDE_ROWS            /**< Počet řádků. */
};

/** @brief Paměť zvýraznění změn okna; nuluje se, když se okno minulý snímek nekreslilo. */
static struct {
    st_UI_CHANGE connected;                   /**< připojení karty */
    st_UI_CHANGE base;                        /**< základna */
    st_UI_CHANGE sel;                         /**< vybraný disk */
    st_UI_CHANGE phase;                       /**< fáze bajtů */
    st_UI_CHANGE latch[2];                    /**< záchyt pro zápis a pro čtení */
    st_UI_CHANGE devctl[3];                   /**< Device Control, SRST, nIEN */
    st_UI_CHANGE status[GIDE_UNITS];          /**< Status disků */
    st_UI_CHANGE error[GIDE_UNITS];           /**< Error disků */
    st_UI_CHANGE cell[GIDE_ROWS][GIDE_UNITS]; /**< buňky tabulky */
    st_UI_CHANGE rtc[4];                      /**< datum, čas, den v týdnu, režim */
    st_UI_CHANGE rtc_bit[6];                  /**< HOLD, STOP, RESET, TEST, MASK, ITRPT/STND */
    st_UI_CHANGE rtc_period;                  /**< bity t1 a t0 */
} s_chg;

/** @brief Číslo snímku, ve kterém se okno naposledy kreslilo. */
static int s_last_frame = -100;

/* ================================================================
 * Sběr hodnot
 * ================================================================ */

/**
 * @brief Stav obrazu disku.
 * @param connected Karta je připojená.
 * @param drv       Disk karty; čte se pod zámkem stavu zařízení.
 */
static en_GIDE_VIEW_IMAGE image_state(bool connected, const st_GIDE_DRIVE *drv)
{
    if (drv->img.fp) return drv->temp ? GIDE_VIEW_IMAGE_TEMP : GIDE_VIEW_IMAGE_OPEN;
    if (!drv->filepath || !drv->filepath[0]) return GIDE_VIEW_IMAGE_NONE;
    if (!connected) return GIDE_VIEW_IMAGE_CARD_OFF;
    return drv->open_result == GIDE_IMG_OK ? GIDE_VIEW_IMAGE_DETACHED : GIDE_VIEW_IMAGE_FAILED;
}

/**
 * @brief Ochrana otevřeného obrazu a její důvod; volba uživatele má přednost, dočasného obrazu se netýká.
 * @param drv Disk karty; čte se pod zámkem stavu zařízení.
 */
static en_GIDE_VIEW_PROTECTION image_protection(const st_GIDE_DRIVE *drv)
{
    if (!drv->img.fp) return GIDE_VIEW_PROT_UNKNOWN;
    if (!drv->img.readonly) return drv->replay_protect ? GIDE_VIEW_PROT_REPLAY : GIDE_VIEW_PROT_NO;
    if (drv->temp) return GIDE_VIEW_PROT_TEMP;
    if (drv->want_readonly) return GIDE_VIEW_PROT_USER;
    return drv->img.in_use ? GIDE_VIEW_PROT_IN_USE : GIDE_VIEW_PROT_FILE;
}

void gide_view_fill(st_GIDE_VIEW *v)
{
    *v = st_GIDE_VIEW();

    const bool lock = !device_state_lock_held();
    if (lock) device_state_lock();
    st_GIDE_CARD card = g_gide.card; /* kopie: výpočty níž nesmějí změnit kartu */
    v->connected = g_gide.connected != 0;
    v->base = g_gide.base;
    for (int u = 0; u < GIDE_UNITS; u++) {
        const st_GIDE_DRIVE *drv = &g_gide.drive[u];
        const char *path = drv->img.fp ? drv->img.path : drv->filepath;
        v->drive[u].image = image_state(v->connected, drv);
        v->drive[u].path = path ? path : "";
        v->drive[u].open_result = drv->open_result;
        v->drive[u].protection = image_protection(drv);
    }
    if (lock) device_state_unlock();

    if (!v->connected) return;
    v->sel = card.ata.sel;
    v->devctl = card.ata.devctl;
    v->phase = card.phase;
    v->latch_lo = card.latch_lo;
    v->latch_hi = card.latch_hi;
    for (int u = 0; u < GIDE_UNITS; u++) {
        st_GIDE_VIEW_DRIVE *d = &v->drive[u];
        d->ata = card.ata.unit[u];
        d->present = d->ata.total_sectors != 0;
        card.ata.sel = (uint8_t)u;
        d->status = gide_ata_get_altstatus(&card.ata);
        d->error = gide_ata_get_reg(&card.ata, 1);
    }
    for (unsigned r = 0; r < 16; r++) {
        v->rtc[r] = gide_rtc_read(&card.rtc, r);
        card.rtc.now = NULL; /* čas se zjistil jednou, všechny číslice patří témuž okamžiku */
    }
}

/* ================================================================
 * Pruh karty a pásy registrů
 * ================================================================ */

/**
 * @brief Textová dvojice pruhu; u odpojené karty je hodnota šedá pomlčka.
 * @param on        Karta je připojená.
 * @param name      Přeložené jméno.
 * @param value     Hodnota.
 * @param chg       Paměť změny.
 * @param chg_value Hodnota, podle které se pozná změna.
 */
static void strip_text(bool on, const char *name, const char *value, st_UI_CHANGE *chg, uint64_t chg_value)
{
    ui_strip_text(name, on ? value : "-", true, on ? UI_STATUS_REC : UI_STATUS_IDLE, chg, on ? chg_value : UINT64_MAX);
}

/**
 * @brief Dvojice pruhu s osmibitovou hex hodnotou; u odpojené karty pomlčka.
 * @param on    Karta je připojená.
 * @param name  Přeložené jméno.
 * @param value Hodnota.
 * @param chg   Paměť změny.
 */
static void strip_hex(bool on, const char *name, uint8_t value, st_UI_CHANGE *chg)
{
    if (on) ui_strip_hex(name, value, 2, chg);
    else strip_text(false, name, NULL, chg, 0);
}

/**
 * @brief Dvojice pruhu s jedním bitem; u odpojené karty pomlčka.
 * @param on   Karta je připojená.
 * @param name Jméno bitu.
 * @param bit  Stav bitu.
 * @param chg  Paměť změny.
 */
static void strip_flag(bool on, const char *name, bool bit, st_UI_CHANGE *chg)
{
    if (on) ui_strip_flag(name, bit, chg);
    else strip_text(false, name, NULL, chg, 0);
}

/**
 * @brief Pruh karty: připojení, výběr disku, datový port a Device Control.
 * @param v Kopie stavu.
 */
static void render_card(const st_GIDE_VIEW *v)
{
    const bool on = v->connected;
    ui_strip_begin();
    ui_strip_flag(_("Connected"), on, &s_chg.connected);
    chip_tooltip(NULL, "connected");
    ui_strip_hex(_("Base address"), v->base, 2, &s_chg.base);
    chip_tooltip(_("First of the 16 ports of the card"), "base");
    strip_text(on, _("Selected drive"), v->sel ? "SLAVE" : "MASTER", &s_chg.sel, v->sel);
    chip_tooltip(_("Bit 4 (DEV) of the last write to the Drive / head register. EXECUTE DEVICE DIAGNOSTIC (0x90), "
                   "the end of a software reset, a machine reset and a power cycle of the card select the master."),
                 "card.ata.sel");
    strip_text(on, _("Next byte"), v->phase ? _("high") : _("low"), &s_chg.phase, v->phase);
    chip_tooltip(_("Which half of the 16-bit word the next access to the data port (base + 8) transfers. "
                   "An access to ports base + 9 to base + 15 returns to the low byte."), "card.phase");
    strip_hex(on, _("Write latch"), v->latch_lo, &s_chg.latch[0]);
    chip_tooltip(_("Low byte of the data word: the written one waits here for the high byte, a read leaves the one it returned"), "card.latch_lo (IC3)");
    strip_hex(on, _("Read latch"), v->latch_hi, &s_chg.latch[1]);
    chip_tooltip(_("High byte of the last word read from the drive; the data port returns it as the second byte. "
                   "Writing the low byte of a word sets it to 0xFF."),
                 "card.latch_hi (IC4)");
    strip_hex(on, "Device Control", v->devctl, &s_chg.devctl[0]);
    chip_tooltip(_("Last byte written to port base + 6; a machine reset and a power cycle of the card clear it"),
                 "card.ata.devctl");
    strip_flag(on, "SRST", (v->devctl & GIDE_DEVCTL_SRST) != 0, &s_chg.devctl[1]);
    chip_tooltip(_("1 = both drives are held in software reset and report BSY"), "devctl, bit 2");
    strip_flag(on, "nIEN", (v->devctl & GIDE_DEVCTL_NIEN) != 0, &s_chg.devctl[2]);
    chip_tooltip(_("1 = the program disabled the drive interrupt; the emulated card has no interrupt"), "devctl, bit 1");
    ui_strip_end();
}

/**
 * @brief Pás jednoho registru disku; u odpojené karty má místo hodnoty pomlčku.
 * @param on       Karta je připojená.
 * @param name     Přeložené jméno disku.
 * @param tag      Přeložené jméno registru.
 * @param value    Hodnota.
 * @param captions Jména bitů od nejvyššího.
 * @param dim_mask Bity, které neplatí.
 * @param chg      Paměť změny.
 */
static void render_band(bool on, const char *name, const char *tag, uint8_t value, const char *const *captions,
                        unsigned dim_mask, st_UI_CHANGE *chg)
{
    ui_reg_band_begin(name, tag);
    if (on) ui_reg_band_value_ex(value, 8, chg, captions, dim_mask);
    else ui_reg_band_decode(NULL, "-", true);
    ui_reg_band_end();
}

/**
 * @brief Pás registru Status jednoho disku.
 * @param on   Karta je připojená.
 * @param d    Disk.
 * @param name Přeložené jméno disku.
 * @param chg  Paměť změny.
 */
static void render_status(bool on, const st_GIDE_VIEW_DRIVE *d, const char *name, st_UI_CHANGE *chg)
{
    static const char *const captions[8] = { "BSY", "DRDY", "DF", "DSC", "DRQ", "CORR", "IDX", "ERR" };
    render_band(on, name, _("status"), d->status, captions, 0u, chg);
    chip_tooltip(_("Status as the program reads it with this drive selected: 0x80 (BSY) during a software reset, "
                   "0x00 when only the other drive is present, 0xFF without drives"), "gide_ata_get_altstatus()");
}

/**
 * @brief Pás registru Error jednoho disku; bez bitu ERR ve Status jsou buňky šedé.
 * @param on   Karta je připojená.
 * @param d    Disk.
 * @param name Přeložené jméno disku.
 * @param chg  Paměť změny.
 */
static void render_error(bool on, const st_GIDE_VIEW_DRIVE *d, const char *name, st_UI_CHANGE *chg)
{
    static const char *const captions[8] = { "-", "UNC", "MC", "IDNF", "MCR", "ABRT", "TK0NF", "AMNF" };
    const bool valid = d->present && (d->status & GIDE_ST_ERR);
    render_band(on, name, _("error"), d->error, captions, valid ? 0u : 0xFFu, chg);
    chip_tooltip(_("The bits are valid only with ERR set in Status: UNC = the image cannot be read or written, "
                   "IDNF = the sector does not exist, ABRT = the command was rejected. "
                   "After a reset the register holds the diagnostic code, 0x01 = passed. "
                   "For a missing drive this is the register of the other drive."), "gide_ata_get_reg(1)");
}

/**
 * @brief Pásy Status a Error obou disků; disk mimo sběrnici je zašedlý.
 * @param v Kopie stavu.
 */
static void render_bands(const st_GIDE_VIEW *v)
{
    const char *const name[GIDE_UNITS] = { _("Master"), _("Slave") };
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(floorf(ui_px(UI_ROW_GAP)), 0.0f));
    if (ImGui::BeginTable("##gide_bands", GIDE_UNITS,
                          ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_NoPadOuterX)) {
        ImGui::TableNextRow();
        for (int u = 0; u < GIDE_UNITS; u++) {
            ImGui::TableSetColumnIndex(u);
            const float alpha = v->drive[u].present ? 1.0f : GIDE_MISSING_ALPHA;
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * alpha);
            render_status(v->connected, &v->drive[u], name[u], &s_chg.status[u]);
            render_error(v->connected, &v->drive[u], name[u], &s_chg.error[u]);
            ImGui::PopStyleVar();
        }
        ImGui::EndTable();
    }
    ImGui::PopStyleVar();
}

/* ================================================================
 * Tabulka disků
 * ================================================================ */

/**
 * @brief Jméno příkazu podle normy ATA-2; nepřekládá se.
 *
 * FLUSH CACHE (E7h) v této revizi normy není, disk ho přijímá jako rozšíření (gide_ata.c).
 * @param cmd Kód příkazu.
 * @return Statický řetězec; "?" u příkazu, který disk odmítá.
 */
static const char *command_name(uint8_t cmd)
{
    switch (cmd & 0xF0) {
    case 0x10: return "RECALIBRATE";
    case 0x70: return "SEEK";
    default: break;
    }
    switch (cmd) {
    case 0x20:
    case 0x21: return "READ SECTORS";
    case 0x30:
    case 0x31: return "WRITE SECTORS";
    case 0x90: return "EXECUTE DEVICE DIAGNOSTIC";
    case 0x91: return "INITIALIZE DEVICE PARAMETERS";
    case 0xE7: return "FLUSH CACHE";
    case 0xEC: return "IDENTIFY DEVICE";
    case 0xEF: return "SET FEATURES";
    default: return "?";
    }
}

/**
 * @brief Buňka s pomlčkou: údaj u disku nemá smysl.
 * @param chg Paměť změny.
 */
static void cell_none(st_UI_CHANGE *chg)
{
    ui_cmp_cell_text("-", true, chg, UINT64_MAX);
}

/**
 * @brief Buňka stavu obrazu; u odpojeného a neotevřitelného obrazu s vysvětlením v bublině.
 * @param d   Disk.
 * @param chg Paměť změny.
 */
static void cell_state(const st_GIDE_VIEW_DRIVE *d, st_UI_CHANGE *chg)
{
    const char *text = "-";
    char tip[512] = "";
    switch (d->image) {
    case GIDE_VIEW_IMAGE_NONE: text = _("not inserted"); break;
    case GIDE_VIEW_IMAGE_CARD_OFF: break;
    case GIDE_VIEW_IMAGE_OPEN: text = _("open"); break;
    case GIDE_VIEW_IMAGE_TEMP: text = _("temporary"); break;
    case GIDE_VIEW_IMAGE_DETACHED:
        text = _("image detached"); /* samotné "detached" je v katalozích HEAD gitu */
        snprintf(tip, sizeof(tip), "%s", _("Detached after snapshot load to protect the image."));
        break;
    case GIDE_VIEW_IMAGE_FAILED:
        text = _("cannot be opened");
        snprintf(tip, sizeof(tip), _("The disk image cannot be used: %s"), _(gide_image_result_text(d->open_result)));
        break;
    }
    ui_cmp_cell_text(text, !d->present, chg, (uint64_t)d->image);
    chip_tooltip(tip, NULL);
}

/**
 * @brief Buňka ochrany: ano / ne a v závorce důvod; u dočasného obrazu o ní rozhodlo vložení.
 * @param d   Disk.
 * @param chg Paměť změny.
 */
static void cell_protection(const st_GIDE_VIEW_DRIVE *d, st_UI_CHANGE *chg)
{
    const char *reason = NULL;
    char buf[96];
    switch (d->protection) {
    case GIDE_VIEW_PROT_UNKNOWN: cell_none(chg); return;
    case GIDE_VIEW_PROT_USER: reason = _("user"); break;
    case GIDE_VIEW_PROT_IN_USE: reason = _("file in use"); break;
    case GIDE_VIEW_PROT_FILE: reason = _("file system"); break;
    case GIDE_VIEW_PROT_TEMP: reason = _("set on insertion"); break;
    case GIDE_VIEW_PROT_REPLAY: reason = _("input replay"); break;
    case GIDE_VIEW_PROT_NO: break;
    }
    if (reason) snprintf(buf, sizeof(buf), "%s (%s)", _("yes"), reason);
    else snprintf(buf, sizeof(buf), "%s", _("no"));
    ui_cmp_cell_text(buf, false, chg, (uint64_t)d->protection);
}

/**
 * @brief Buňka jednoho řádku s údajem z registrů, geometrie nebo přenosu přítomného disku.
 * @param row Řádek od GIDE_ROW_TOTAL dál.
 * @param a   Disk.
 * @param chg Paměť změny.
 */
static void cell_ata(en_GIDE_ROW row, const st_GIDE_ATA_UNIT *a, st_UI_CHANGE *chg)
{
    char buf[64];
    const bool lba = (a->devhead & GIDE_DH_LBA) != 0;
    const uint32_t mb = 1024u * 1024u / GIDE_SECTOR_SIZE; /* sektorů v 1 MB */
    switch (row) {
    case GIDE_ROW_TOTAL:
        if (a->total_sectors < mb) /* nejmenší obraz má 504 KB */
            snprintf(buf, sizeof(buf), "%u (%u KB)", (unsigned)a->total_sectors,
                     (unsigned)(a->total_sectors / (1024u / GIDE_SECTOR_SIZE)));
        else
            snprintf(buf, sizeof(buf), "%u (%u MB)", (unsigned)a->total_sectors, (unsigned)(a->total_sectors / mb));
        ui_cmp_cell_text(buf, false, chg, a->total_sectors);
        break;
    case GIDE_ROW_GEOMETRY:
        snprintf(buf, sizeof(buf), "%u / %u / %u", a->cyls, a->heads, a->spt);
        ui_cmp_cell_text(buf, false, chg, ((uint64_t)a->cyls << 16) | ((unsigned)a->heads << 8) | a->spt);
        break;
    case GIDE_ROW_FEATURES: ui_cmp_cell_hex(a->features, 2, NULL, false, chg); break;
    case GIDE_ROW_COUNT_REG: ui_cmp_cell_hexdec(a->count, 2, chg); break;
    case GIDE_ROW_SECTOR: ui_cmp_cell_hexdec(a->sector, 2, chg); break;
    case GIDE_ROW_CYLINDER: ui_cmp_cell_hexdec(((unsigned)a->cyl_hi << 8) | a->cyl_lo, 4, chg); break;
    case GIDE_ROW_DEVHEAD: ui_cmp_cell_hex(a->devhead, 2, NULL, false, chg); break;
    case GIDE_ROW_ADDRESSING: ui_cmp_cell_text(lba ? "LBA" : "CHS", false, chg, lba ? 1u : 0u); break;
    case GIDE_ROW_CMD:
        if (a->cmd_seen) ui_cmp_cell_hex(a->last_cmd, 2, command_name(a->last_cmd), false, chg);
        else cell_none(chg);
        break;
    case GIDE_ROW_XFER:
        ui_cmp_cell_text(a->xfer == GIDE_XFER_NONE ? _("none") : a->xfer == GIDE_XFER_IN ? _("read") : _("write"),
                         a->xfer == GIDE_XFER_NONE, chg, (uint64_t)a->xfer);
        break;
    case GIDE_ROW_LBA:
        if (a->xfer == GIDE_XFER_NONE || a->identify) {
            cell_none(chg);
            break;
        }
        snprintf(buf, sizeof(buf), "%u", (unsigned)a->lba);
        ui_cmp_cell_hex(a->lba, 7, buf, false, chg);
        break;
    case GIDE_ROW_POS:
        if (a->xfer == GIDE_XFER_NONE) {
            cell_none(chg);
            break;
        }
        snprintf(buf, sizeof(buf), "%u / %u", a->word_pos, (unsigned)(GIDE_SECTOR_SIZE / 2));
        ui_cmp_cell_text(buf, false, chg, a->word_pos);
        break;
    case GIDE_ROW_REMAINING:
        if (a->xfer == GIDE_XFER_NONE) {
            cell_none(chg);
            break;
        }
        snprintf(buf, sizeof(buf), "%u", a->remaining);
        ui_cmp_cell_text(buf, false, chg, a->remaining);
        break;
    default: break;
    }
}

/**
 * @brief Řádek tabulky s údajem disku; disk, který na sběrnici není, má pomlčku.
 * @param v        Kopie stavu.
 * @param row      Řádek.
 * @param name     Přeložené jméno řádku.
 * @param text     Přeložený popis do bubliny, nebo NULL.
 * @param internal Jméno pole struktury.
 */
static void row_ata(const st_GIDE_VIEW *v, en_GIDE_ROW row, const char *name, const char *text, const char *internal)
{
    ui_cmp_row(name);
    chip_tooltip(text, internal);
    for (int u = 0; u < GIDE_UNITS; u++) {
        if (v->drive[u].present) cell_ata(row, &v->drive[u].ata, &s_chg.cell[row][u]);
        else cell_none(&s_chg.cell[row][u]);
    }
}

/**
 * @brief Porovnávací tabulka disků: obraz, registry a přenos.
 * @param v Kopie stavu.
 */
static void render_drives(const st_GIDE_VIEW *v)
{
    const char *const columns[GIDE_UNITS] = { _("Master"), _("Slave") };
    if (!ui_cmp_table_begin("gide_drives", columns, GIDE_UNITS)) return;

    ui_cmp_row(_("State"));
    chip_tooltip(NULL, "img.fp, temp, open_result");
    for (int u = 0; u < GIDE_UNITS; u++) cell_state(&v->drive[u], &s_chg.cell[GIDE_ROW_STATE][u]);
    ui_cmp_row(_("Image file"));
    chip_tooltip(NULL, "img.path, filepath");
    for (int u = 0; u < GIDE_UNITS; u++) {
        if (v->drive[u].path.empty()) cell_none(NULL);
        else ui_cmp_cell_path(v->drive[u].path.c_str(), !v->drive[u].present);
    }
    ui_cmp_row(_("Read-only"));
    chip_tooltip(_("Effective write protection and its reason; a write command then ends with ABRT"),
                 "img.readonly, want_readonly, img.in_use, replay_protect");
    for (int u = 0; u < GIDE_UNITS; u++) cell_protection(&v->drive[u], &s_chg.cell[GIDE_ROW_PROTECTION][u]);
    row_ata(v, GIDE_ROW_TOTAL, _("Total sectors"), _("Number of 512-byte sectors and the capacity"), "total_sectors");
    row_ata(v, GIDE_ROW_GEOMETRY, _("Geometry C/H/S"),
            _("Current geometry; INITIALIZE DEVICE PARAMETERS changes it, a reset restores 16 heads and 63 sectors"),
            "cyls, heads, spt");

    ui_cmp_divider();
    row_ata(v, GIDE_ROW_FEATURES, _("Features"), NULL, "features");
    row_ata(v, GIDE_ROW_COUNT_REG, _("Sector count"), NULL, "count");
    row_ata(v, GIDE_ROW_SECTOR, _("Sector number"), NULL, "sector");
    row_ata(v, GIDE_ROW_CYLINDER, _("Cylinder"), NULL, "cyl_hi, cyl_lo");
    row_ata(v, GIDE_ROW_DEVHEAD, _("Drive / head"), NULL, "devhead");
    row_ata(v, GIDE_ROW_ADDRESSING, _("Addressing"), NULL, "devhead, bit 6");

    ui_cmp_divider();
    row_ata(v, GIDE_ROW_CMD, _("Last command"),
            _("Last command the drive received, also when the drive rejected it. "
              "Not known after a snapshot load and a power cycle of the card."), "last_cmd");
    row_ata(v, GIDE_ROW_XFER, _("Transfer"), NULL, "xfer");
    row_ata(v, GIDE_ROW_LBA, _("Current LBA"), _("Sector being transferred; IDENTIFY DEVICE has none"), "lba");
    row_ata(v, GIDE_ROW_POS, _("Position in sector"), _("Next 16-bit word / words in a sector"), "word_pos");
    row_ata(v, GIDE_ROW_REMAINING, _("Sectors remaining"), _("Including the sector being transferred"), "remaining");
    ui_cmp_table_end();
}

/* ================================================================
 * Hodiny
 * ================================================================ */

/**
 * @brief Hodnota několika registrů hodin jako číslo pro poznání změny.
 * @param rtc   Registry.
 * @param first První registr.
 * @param count Počet registrů, nejvýš 8.
 */
static uint64_t rtc_key(const uint8_t *rtc, int first, int count)
{
    uint64_t k = 0;
    for (int i = 0; i < count; i++) k = (k << 4) | rtc[first + i];
    return k;
}

/**
 * @brief Oddíl hodin: datum, čas a řídicí bity registrů D, E a F.
 *
 * Číslice se ukazují, jak je karta drží; neplatná (větší než 9) je vidět jako hex číslice.
 * @param v Kopie stavu.
 */
static void render_clock(const st_GIDE_VIEW *v)
{
    static const char *const period[4] = { "1/64 s", "1 s", "1 min", "1 h" };
    const char *const days[7] = { _("Sunday"), _("Monday"), _("Tuesday"), _("Wednesday"), _("Thursday"), _("Friday"), _("Saturday") };
    const uint8_t *r = v->rtc;
    const bool on = v->connected;
    const bool h24 = (r[15] & GIDE_RTC_F_24H) != 0;
    char date[16], time[24], day[64];
    snprintf(date, sizeof(date), "%X%X-%X%X-%X%X", r[11], r[10], r[9], r[8], r[7], r[6]);
    snprintf(time, sizeof(time), "%X%X:%X%X:%X%X%s", r[5] & 3u, r[4], r[3], r[2], r[1], r[0], h24 ? "" : (r[5] & 4u) ? " PM" : " AM");
    if (r[12] < 7) snprintf(day, sizeof(day), "%u (%s)", r[12], days[r[12]]);
    else snprintf(day, sizeof(day), "%u", r[12]);

    ui_chip_section(_("Clock"));
    ui_strip_begin();
    strip_text(on, _("Date"), date, &s_chg.rtc[0], rtc_key(r, 6, 6));
    chip_tooltip(_("Year, month and day as the digits of the clock"), "RTC 6 - 11");
    strip_text(on, _("Time of day"), time, &s_chg.rtc[1], rtc_key(r, 0, 6));
    chip_tooltip(NULL, "RTC 0 - 5");
    strip_text(on, _("Day of week"), day, &s_chg.rtc[2], r[12]);
    chip_tooltip(NULL, "RTC 12");
    strip_text(on, _("Mode"), h24 ? "24 h" : "12 h", &s_chg.rtc[3], h24 ? 1u : 0u);
    chip_tooltip(NULL, "RTC 15, bit 2");
    strip_flag(on, "HOLD", (r[13] & GIDE_RTC_D_HOLD) != 0, &s_chg.rtc_bit[0]);
    chip_tooltip(_("1 = the digits are frozen for reading"), "RTC 13, bit 0");
    strip_flag(on, "STOP", (r[15] & GIDE_RTC_F_STOP) != 0, &s_chg.rtc_bit[1]);
    chip_tooltip(_("1 = the clock is stopped"), "RTC 15, bit 1");
    strip_flag(on, "RESET", (r[15] & GIDE_RTC_F_RESET) != 0, &s_chg.rtc_bit[2]);
    chip_tooltip(_("1 = the clock is stopped"), "RTC 15, bit 0");
    strip_flag(on, "TEST", (r[15] & GIDE_RTC_F_TEST) != 0, &s_chg.rtc_bit[3]);
    chip_tooltip(NULL, "RTC 15, bit 3");
    strip_flag(on, "MASK", (r[14] & GIDE_RTC_E_MASK) != 0, &s_chg.rtc_bit[4]);
    chip_tooltip(_("1 = the output of the clock is disabled; the card does not use it"), "RTC 14, bit 0");
    strip_flag(on, "ITRPT/STND", (r[14] & GIDE_RTC_E_ITRPT) != 0, &s_chg.rtc_bit[5]);
    chip_tooltip(NULL, "RTC 14, bit 1");
    strip_text(on, _("Period"), period[r[14] >> 2], &s_chg.rtc_period, r[14] >> 2);
    chip_tooltip(NULL, "RTC 14, bits 3 - 2 (t1, t0)");
    ui_strip_end();
}

#endif /* CFG_HWEXT_HAVE_GIDE */

void imgui_gide_state_window(bool *p_open)
{
#if CFG_HWEXT_HAVE_GIDE
    const st_UI_WINDOW_SPEC win_spec = { _("GIDE State"), "gide_state", GIDE_WINDOW_W, 0.0f, GIDE_WINDOW_W, 0.0f,
                                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize, UI_WINDOW_PLACE_PORTRAIT,
                                         UI_WINDOW_KIND_FORM };
    if (ui_window_begin(&win_spec, p_open)) {
        const bool do_close = ui_window_escape_pressed();
        if (ui_change_frame_gap(&s_last_frame)) memset(&s_chg, 0, sizeof(s_chg));
        st_GIDE_VIEW v;
        gide_view_fill(&v);
        render_card(&v);
        render_bands(&v);
        render_drives(&v);
        render_clock(&v);
        if (do_close) *p_open = false;
    }
    ui_window_end();
#else
    (void)p_open;
#endif
}
