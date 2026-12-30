/**
 * @file fdc_window.cpp
 * @brief Debugger: okno stavu řadičů pružných disků (FDC State).
 *
 * Živý pohled na vnitřní stav obou instancí řadiče WD279x, obnovovaný každý
 * snímek:
 *  - záložky FDC0 / FDC1, vpravo v řadě záložek příznak připojení řadiče;
 *  - vlevo seznam devíti registrů s bitovými buňkami (pět registrů čipu
 *    a čtyři porty řadiče);
 *  - vpravo stav přenosu, příznaky a stav čtení / zápisu stopy;
 *  - dole porovnávací tabulka čtyř mechanik.
 *
 * Bity registrů STATUS a COMMAND okno nepojmenovává (význam bitů STATUS
 * závisí na typu příkazu, viz řádek "Status semantics"); poznámku s rozpisem
 * má jen port Motor (fdc_motor_note()).
 *
 * Stav se čte pod zámkem stavu zařízení (device_state_lock(), viz fdc.h,
 * popis st_FDDrive): pod zámkem se jen zkopírují skaláry a jména souborů do
 * místní struktury, kreslí se až po odemknutí. Okno nic nezapisuje a nevolá
 * žádnou funkci řadiče s vedlejším účinkem.
 *
 * Hodnota, která se změnila po klidu, je UI_CHANGE_HOLD_S jantarová. Řádky
 * nesou lidské popisky; název pole struktury je v bublině.
 *
 * License: GPLv3.
 */

#include "ui-imgui/uikit/ui_chip.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"
#include "main.h"
#include "libs/sdlapp/sdlapp.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "i18n.h"

#include "mzarch/mzarch_config.h"

#include "ui-imgui/debugger/chip_window_helpers.h"

#if CFG_HWEXT_HAVE_FDC
#include "device_request.h"
#include "hw-generic/fdc/fdc.h"

#include "hw-generic/fdc/wd279x.h"
#endif

extern "C"
{
    void imgui_fdc_state_window(bool *p_open);
}

#if CFG_HWEXT_HAVE_FDC

/** @brief Logická šířka okna FDC State. */
#define FDC_WINDOW_W 900.0f
/** @brief Podíl šířky obsahu, který zabírá levý sloupec se seznamem registrů. */
#define FDC_LEFT_FRAC 0.62f
/** @brief Délka kopie jména souboru obrazu, včetně nuly (shodná s polem st_FDDrive::filename). */
#define FDC_VIEW_FILENAME_MAX 1024

/**
 * @brief Kopie stavu jedné mechaniky pořízená pod zámkem stavu zařízení.
 *
 * Invariant: `filename` je vždy ukončené nulou.
 */
struct st_FDC_VIEW_DRIVE
{
    bool mounted;                         /**< mechanika má otevřený obraz */
    char filename[FDC_VIEW_FILENAME_MAX]; /**< cesta k obrazu (st_FDDrive::filename) */
    int storage_mode;                     /**< en_FDC_STORAGE_MODE */
    bool readonly;                        /**< výsledná ochrana proti zápisu */
    bool user_readonly;                   /**< ochrana nastavená uživatelem */
    bool fs_readonly;                     /**< ochrana zjištěná ze souborového systému */
    bool replay_protect;                  /**< ochrana po přehrání záznamu vstupů */
    bool geometry_valid;                  /**< pole geometrie platí */
    unsigned tracks;                      /**< počet stop na stranu */
    unsigned sides;                       /**< počet stran */
    unsigned total_tracks;                /**< celkový počet absolutních stop */
    unsigned image_size;                  /**< velikost obrazu v bajtech */
};

/**
 * @brief Kopie stavu jednoho řadiče pořízená pod zámkem stavu zařízení.
 *
 * Nese jen to, co okno kreslí. Plní ji fdc_view_fill(); kreslení už na
 * `g_fdc` nesahá.
 */
struct st_FDC_VIEW
{
    bool wd1773;
    bool motor_running;
    int selected_drive;
    unsigned timed_stage;
    bool connected;                  /**< řadič je připojený na sběrnici */
    uint8_t reg_status;              /**< regSTATUS */
    uint8_t reg_command;             /**< regCOMMAND */
    uint8_t reg_track;               /**< regTRACK */
    uint8_t reg_sector;              /**< regSECTOR */
    uint8_t reg_data;                /**< regDATA */
    uint8_t motor;                   /**< MOTOR */
    uint8_t side;                    /**< SIDE */
    uint8_t density;                 /**< DENSITY */
    uint8_t eint;                    /**< EINT */
    unsigned data_counter;           /**< data_counter */
    unsigned buffer_pos;             /**< buffer_pos */
    unsigned current_sector_size;    /**< current_sector_size */
    unsigned status_mode;            /**< en_WD279X_STATUS_MODE */
    unsigned multiblock_rw;          /**< multiblock_rw */
    unsigned reading_status_counter; /**< reading_status_counter */
    unsigned wait_for_int;           /**< waitForInt */
    unsigned positioned_track;       /**< positioned_track */
    unsigned positioned_side;        /**< positioned_side */
    unsigned positioned_sector;      /**< positioned_sector */
    bool intrq_active;               /**< intrq_active */
    bool pending_busy_status;        /**< pending_busy_status */
    bool pending_drq;                /**< pending_drq */
    int direction_latch;             /**< direction_latch (+1 / -1) */
    unsigned write_track_stage;      /**< write_track_stage */
    unsigned write_track_counter;    /**< write_track_counter */
    unsigned rt_sectors;             /**< rt_sectors */
    unsigned rt_sector_bytes;        /**< rt_sector_bytes */
    unsigned rt_ssize_code;          /**< rt_ssize_code */
    int rt_cached_sec_idx;           /**< rt_cached_sec_idx (-1 = žádný) */
    st_FDC_VIEW_DRIVE drive[FDC_NUM_DRIVES]; /**< mechaniky 0 až 3 */
};

/** @brief Řádky porovnávací tabulky mechanik, které mají paměť zvýraznění změny. */
enum en_FDC_DRIVE_ROW
{
    FDC_DROW_DISK = 0,     /**< Disk */
    FDC_DROW_STORAGE,      /**< Storage */
    FDC_DROW_READONLY,     /**< Read-only */
    FDC_DROW_GEOMETRY,     /**< Geometry */
    FDC_DROW_TOTAL_TRACKS, /**< Total tracks */
    FDC_DROW_IMAGE_SIZE,   /**< Image size */
    FDC_DROW_COUNT
};

/** @brief Paměť zvýraznění změn jednoho řadiče. */
struct st_FDC_CHG
{
    st_UI_CHANGE reg[9];                                /**< registry v pořadí seznamu */
    st_UI_CHANGE data_counter;                          /**< Bytes remaining */
    st_UI_CHANGE buffer_pos;                            /**< Buffer position */
    st_UI_CHANGE sector_size;                           /**< Sector size */
    st_UI_CHANGE status_mode;                           /**< Status semantics */
    st_UI_CHANGE status_reads;                          /**< STATUS reads in a row */
    st_UI_CHANGE wait_for_int;                          /**< HD Patch INT throttle */
    st_UI_CHANGE head;                                  /**< Head track / side / sector */
    st_UI_CHANGE intrq;                                 /**< INTRQ */
    st_UI_CHANGE busy_pending;                          /**< BUSY pending */
    st_UI_CHANGE drq_delayed;                           /**< DRQ delayed */
    st_UI_CHANGE direction;                             /**< Step direction */
    st_UI_CHANGE wt_stage;                              /**< Format stage */
    st_UI_CHANGE wt_counter;                            /**< Format bytes in stage */
    st_UI_CHANGE rt_sectors;                            /**< Sectors on track */
    st_UI_CHANGE rt_sector_bytes;                       /**< Sector size (bytes) */
    st_UI_CHANGE rt_ssize_code;                         /**< Sector size code */
    st_UI_CHANGE rt_cached;                             /**< Buffered sector index */
    st_UI_CHANGE drive[FDC_DROW_COUNT][FDC_NUM_DRIVES]; /**< buňky tabulky mechanik */
};

/**
 * @brief Paměť zvýraznění změn okna (obě instance řadiče).
 *
 * Nuluje se, když se okno minulý snímek nekreslilo (po otevření začíná bez historie).
 */
static st_FDC_CHG s_chg[FDC_INSTANCE_COUNT];

/** @brief Číslo snímku, ve kterém se okno naposledy kreslilo. */
static int s_last_frame = -100;

/** @brief Jména fází formátování stopy (write_track_stage 0 až 5) z původní bubliny řádku; nepřekládají se. */
static const char *const k_fdc_format_stage_names[] = {
    "idle", "wait IDAM", "ID", "data", "wait next", "done",
};

/** @brief Počet položek pole. */
#define FDC_COUNTOF(a) ((unsigned)(sizeof(a) / sizeof((a)[0])))

/**
 * @brief Zkopíruje stav všech instancí řadiče do místních struktur.
 *
 * Kopíruje pod zámkem stavu zařízení, aby emulátorové vlákno mezitím
 * neprovedlo zásah (vložení nebo vysunutí diskety), který mění jména
 * souborů a geometrii. Pod zámkem se nevolá ImGui a nic se nealokuje.
 * Registry čipu mění emulátorové vlákno i mimo zásahy; čtou se jako skaláry
 * bez další synchronizace, stejně jako v ostatních oknech stavu čipů.
 *
 * @param[out] view Pole FDC_INSTANCE_COUNT struktur; nesmí být NULL.
 * @pre UI vlákno. Drží-li volající zámek stavu zařízení už sám, funkce ho znovu nebere (zámek není rekurzivní).
 * @post Zámek je ve stejném stavu jako před voláním.
 */
static void fdc_view_fill(st_FDC_VIEW *view)
{
    const bool take_lock = !device_state_lock_held();
    if (take_lock) device_state_lock();
    for (unsigned n = 0; n < FDC_INSTANCE_COUNT; n++)
    {
        st_FDC *fdc = &g_fdc[n];
        st_WD279X *c = &fdc->wd279x;
        st_FDC_VIEW *v = &view[n];
        v->connected = fdc->connected == FDC_CONNECTED;
        v->wd1773 = c->wd1773;
        v->selected_drive = sfd800_drive(&c->sfd800);
        v->motor_running = sfd800_motor(&c->sfd800);
        v->timed_stage = c->timed_stage;
        v->reg_status = c->wd1773 ? wd279x_mirror_status_get(c) : c->regSTATUS;
        v->reg_command = c->regCOMMAND;
        v->reg_track = c->regTRACK;
        v->reg_sector = c->regSECTOR;
        v->reg_data = c->regDATA;
        v->motor = c->MOTOR;
        v->side = c->SIDE;
        v->density = c->DENSITY;
        v->eint = c->EINT;
        v->data_counter = c->data_counter;
        v->buffer_pos = c->buffer_pos;
        v->current_sector_size = c->current_sector_size;
        v->status_mode = (unsigned)c->status_mode;
        v->multiblock_rw = c->multiblock_rw;
        v->reading_status_counter = c->reading_status_counter;
        v->wait_for_int = c->waitForInt;
        v->positioned_track = c->positioned_track;
        v->positioned_side = c->positioned_side;
        v->positioned_sector = c->positioned_sector;
        v->intrq_active = c->intrq_active != 0;
        v->pending_busy_status = c->pending_busy_status != 0;
        v->pending_drq = c->wd1773 ?
            c->status_mode == WD279X_STATUS_MODE_TYPE_II_III && (c->regSTATUS & 2) : c->pending_drq != 0;
        v->direction_latch = (int)c->direction_latch;
        v->write_track_stage = c->write_track_stage;
        v->write_track_counter = c->write_track_counter;
        v->rt_sectors = c->rt_sectors;
        v->rt_sector_bytes = c->rt_sector_bytes;
        v->rt_ssize_code = c->rt_ssize_code;
        v->rt_cached_sec_idx = (int)c->rt_cached_sec_idx;
        for (unsigned i = 0; i < FDC_NUM_DRIVES; i++)
        {
            const st_FDDrive *d = &fdc->drive[i];
            st_FDC_VIEW_DRIVE *vd = &v->drive[i];
            vd->mounted = d->mounted != 0;
            memcpy(vd->filename, d->filename, sizeof(vd->filename));
            vd->filename[sizeof(vd->filename) - 1] = '\0';
            vd->storage_mode = (int)d->storage_mode;
            vd->readonly = d->readonly != 0;
            vd->user_readonly = d->user_readonly != 0;
            vd->fs_readonly = d->fs_readonly != 0;
            vd->replay_protect = d->replay_protect != 0;
            vd->geometry_valid = d->geometry_valid != 0;
            vd->tracks = d->geometry.tracks;
            vd->sides = d->geometry.sides;
            vd->total_tracks = d->geometry.total_tracks;
            vd->image_size = d->geometry.image_size;
        }
    }
    if (take_lock) device_state_unlock();
}

/**
 * @brief Poznámka řádku Motor: mechanika a stav motoru.
 *
 * Bity 0 až 1 vybírají mechaniku (wd279x.c, current_drive(): `MOTOR & 0x03`),
 * bit 7 zapíná motor. Bit 2 (EDR) řídí při zápisu na port, zda se číslo
 * mechaniky přijme; do uložené hodnoty se nezapisuje (zápis maskuje 0x83),
 * proto ho poznámka neuvádí.
 *
 * @param motor     Hodnota portu.
 * @param[out] buf  Výstupní text, vždy ukončený nulou.
 * @param      size Velikost výstupu v bajtech (> 0).
 */
static void fdc_motor_note(uint8_t motor, char *buf, size_t size)
{
    if (motor & 0x80u) snprintf(buf, size, _("drive %u, motor on"), (unsigned)(motor & 0x03u));
    else snprintf(buf, size, _("drive %u, motor off"), (unsigned)(motor & 0x03u));
}

/**
 * @brief Seznam devíti registrů řadiče.
 * @param v   Kopie stavu řadiče.
 * @param chg Paměť zvýraznění změn řadiče.
 */
static void render_fdc_registers(const st_FDC_VIEW *v, st_FDC_CHG *chg)
{
    char motor_note[96];
    fdc_motor_note(v->motor, motor_note, sizeof(motor_note));
    if (v->wd1773) {
        snprintf(motor_note, sizeof(motor_note), _("Drive %d, motor %s"),
                 v->selected_drive, v->motor_running ? _("on") : _("off"));
        ui_chip_section("SFD800 (WD1773)");
        ImGui::Text(_("Z80 bus D8–DB: %02X %02X %02X %02X"), v->reg_status ^ 0xff,
                    v->reg_track ^ 0xff, v->reg_sector ^ 0xff, v->reg_data ^ 0xff);
    }

    ui_chip_section(_("Registers"));
    if (!ui_reg_list_begin("fdc_regs")) return;
    ui_reg_list_row("STATUS", v->reg_status, 8, NULL, &chg->reg[0]);
    chip_tooltip(_("Status register (semantics per type I/II/III)"), "regSTATUS");
    ui_reg_list_row("COMMAND", v->reg_command, 8, NULL, &chg->reg[1]);
    chip_tooltip(_("Last received command (true-bus opcode)"), "regCOMMAND");
    ui_reg_list_row("TRACK", v->reg_track, 8, NULL, &chg->reg[2]);
    chip_tooltip(NULL, "regTRACK");
    ui_reg_list_row("SECTOR", v->reg_sector, 8, NULL, &chg->reg[3]);
    chip_tooltip(NULL, "regSECTOR");
    ui_reg_list_row("DATA", v->reg_data, 8, NULL, &chg->reg[4]);
    chip_tooltip(NULL, "regDATA");
    ui_reg_list_row(_("Motor / drive select"), v->motor, 8, motor_note, &chg->reg[5]);
    chip_tooltip(_("bit 0..1 = drive id, bit 2 = EDR, bit 7 = motor"), "MOTOR");
    ui_reg_list_row(_("Side"), v->side, 8, NULL, &chg->reg[6]);
    chip_tooltip(NULL, "SIDE");
    ui_reg_list_row(_("Density"), v->density, 8, NULL, &chg->reg[7]);
    chip_tooltip(NULL, "DENSITY");
    if (!v->wd1773) {
        ui_reg_list_row(_("HD Patch INT enable"), v->eint, 8, NULL, &chg->reg[8]);
        chip_tooltip(_("HD Patch interrupt enable (port 0xDF)"), "EINT");
    }
    ui_reg_list_end();
}

/**
 * @brief Řádek tabulky "jméno hodnota" s desítkovým číslem.
 * @param name     Přeložené jméno řádku.
 * @param tip      Přeložený text bubliny; NULL = jen interní název.
 * @param internal Název pole struktury (do bubliny).
 * @param value    Hodnota.
 * @param chg      Paměť změny.
 */
static void kv_dec(const char *name, const char *tip, const char *internal, unsigned value, st_UI_CHANGE *chg)
{
    char buf[16];
    snprintf(buf, sizeof(buf), "%u", value);
    ui_kv_row(name);
    chip_tooltip(tip, internal);
    ui_kv_text(buf, false, chg, value);
}

/**
 * @brief Pravý sloupec: stav přenosu, příznaky a stav čtení / zápisu stopy.
 * @param v   Kopie stavu řadiče.
 * @param chg Paměť zvýraznění změn řadiče.
 */
static void render_fdc_state(const st_FDC_VIEW *v, st_FDC_CHG *chg)
{
    char buf[64];

    ui_chip_section(_("Transfer"));
    if (v->wd1773) ImGui::Text(_("Command phase: %u"), v->timed_stage);
    if (ui_kv_table_begin("fdc_xfer"))
    {
        kv_dec(_("Bytes remaining"), _("Bytes remaining in R/W transfer (0 = idle)"), "data_counter", v->data_counter, &chg->data_counter);
        kv_dec(_("Buffer position"), NULL, "buffer_pos", v->buffer_pos, &chg->buffer_pos);
        kv_dec(_("Sector size (bytes)"), NULL, "current_sector_size", v->current_sector_size, &chg->sector_size);

        ui_kv_row(_("Status semantics"));
        chip_tooltip(_("0 = Type I, 1 = Type II/III"), "status_mode");
        ui_kv_text(v->status_mode == (unsigned)WD279X_STATUS_MODE_TYPE_I ? "Type I" : "Type II/III", false, &chg->status_mode, v->status_mode);

        ui_kv_row(_("Multi-sector R/W"));
        chip_tooltip(NULL, "multiblock_rw");
        ui_flag(v->multiblock_rw != 0);

        kv_dec(_("STATUS reads in a row"), NULL, "reading_status_counter", v->reading_status_counter, &chg->status_reads);
        kv_dec(_("HD Patch INT throttle"), _("HD Patch INT throttle counter (> 2 fires)"), "waitForInt", v->wait_for_int, &chg->wait_for_int);

        snprintf(buf, sizeof(buf), "%u / %u / %u", v->positioned_track, v->positioned_side, v->positioned_sector);
        ui_kv_row(_("Head track / side / sector"));
        chip_tooltip(NULL, "positioned_track, positioned_side, positioned_sector");
        ui_kv_text(buf, false, &chg->head,
                   ((uint64_t)v->positioned_track << 16) | ((uint64_t)v->positioned_side << 8) | (uint64_t)v->positioned_sector);
        ui_kv_table_end();
    }

    ui_chip_section(_("Flags"));
    ui_strip_begin();
    ui_strip_flag("INTRQ", v->intrq_active, &chg->intrq);
    chip_tooltip(NULL, "intrq_active");
    ui_strip_flag(_("BUSY pending"), v->pending_busy_status, &chg->busy_pending);
    chip_tooltip(_("The next STATUS read returns BUSY"), "pending_busy_status");
    ui_strip_flag(_("DRQ delayed"), v->pending_drq, &chg->drq_delayed);
    chip_tooltip(_("The next STATUS read returns BUSY without DRQ"), "pending_drq");
    snprintf(buf, sizeof(buf), "%+d", v->direction_latch);
    ui_strip_text(_("Step direction"), buf, true, UI_STATUS_REC, &chg->direction, (uint64_t)(int64_t)v->direction_latch);
    chip_tooltip(_("+1 = the last step went inwards, -1 = outwards"), "direction_latch");
    ui_strip_end();

    ui_chip_section(_("Track read / write"));
    if (ui_kv_table_begin("fdc_type3"))
    {
        ui_kv_row(_("Format stage"));
        chip_tooltip(_("0=idle, 1=wait IDAM, 2=ID, 3=data, 4=wait next, 5=done"), "write_track_stage");
        if (v->write_track_stage < FDC_COUNTOF(k_fdc_format_stage_names))
            snprintf(buf, sizeof(buf), "%u  %s", v->write_track_stage, k_fdc_format_stage_names[v->write_track_stage]);
        else
            snprintf(buf, sizeof(buf), "%u", v->write_track_stage);
        ui_kv_text(buf, false, &chg->wt_stage, v->write_track_stage);

        kv_dec(_("Format bytes in stage"), NULL, "write_track_counter", v->write_track_counter, &chg->wt_counter);
        kv_dec(_("Sectors on track"), NULL, "rt_sectors", v->rt_sectors, &chg->rt_sectors);
        kv_dec(_("Sector size (bytes)"), NULL, "rt_sector_bytes", v->rt_sector_bytes, &chg->rt_sector_bytes);
        kv_dec(_("Sector size code"), NULL, "rt_ssize_code", v->rt_ssize_code, &chg->rt_ssize_code);

        /* index je int8_t a -1 znamená "žádný sektor v bufferu" (wd279x.h) */
        ui_kv_row(_("Buffered sector index"));
        chip_tooltip(NULL, "rt_cached_sec_idx");
        if (v->rt_cached_sec_idx < 0)
        {
            ui_kv_text("-", true, &chg->rt_cached, (uint64_t)(int64_t)v->rt_cached_sec_idx);
        }
        else
        {
            snprintf(buf, sizeof(buf), "%d", v->rt_cached_sec_idx);
            ui_kv_text(buf, false, &chg->rt_cached, (uint64_t)(int64_t)v->rt_cached_sec_idx);
        }
        ui_kv_table_end();
    }
}

/**
 * @brief Porovnávací tabulka čtyř mechanik řadiče.
 * @param v   Kopie stavu řadiče.
 * @param chg Paměť zvýraznění změn řadiče.
 */
static void render_fdc_drives(const st_FDC_VIEW *v, st_FDC_CHG *chg)
{
    static const char *const columns[FDC_NUM_DRIVES] = {"FDD 0", "FDD 1", "FDD 2", "FDD 3"};
    char buf[96];

    ui_chip_section(_("Drives"));
    if (!ui_cmp_table_begin("fdc_drives", columns, FDC_NUM_DRIVES)) return;

    ui_cmp_row(_("Disk"));
    chip_tooltip(NULL, "mounted");
    for (unsigned i = 0; i < FDC_NUM_DRIVES; i++)
    {
        const bool m = v->drive[i].mounted;
        ui_cmp_cell_text(m ? _("mounted") : _("empty"), !m, &chg->drive[FDC_DROW_DISK][i], m ? 1u : 0u);
    }

    ui_cmp_row(_("File"));
    chip_tooltip(NULL, "filename");
    for (unsigned i = 0; i < FDC_NUM_DRIVES; i++)
    {
        if (v->drive[i].mounted) ui_cmp_cell_path(v->drive[i].filename, false);
        else ui_cmp_cell_text("-", true, NULL, 0);
    }

    ui_cmp_row(_("Storage"));
    chip_tooltip(NULL, "storage_mode");
    for (unsigned i = 0; i < FDC_NUM_DRIVES; i++)
    {
        const int mode = v->drive[i].storage_mode;
        const char *text = (mode == FDC_STORAGE_DIRECT) ? _("direct") : (mode == FDC_STORAGE_DISCARD) ? _("discard") : _("cached");
        ui_cmp_cell_text(text, !v->drive[i].mounted, &chg->drive[FDC_DROW_STORAGE][i], (uint64_t)mode);
    }

    ui_cmp_row(_("Read-only"));
    chip_tooltip(_("Effective write protection; in brackets the reasons kept separately (user setting, file system, input replay until reset)"),
                 "readonly, user_readonly, fs_readonly, replay_protect");
    for (unsigned i = 0; i < FDC_NUM_DRIVES; i++)
    {
        const st_FDC_VIEW_DRIVE *d = &v->drive[i];
        chip_protection_text(d->readonly, d->user_readonly ? _("user") : NULL, d->fs_readonly ? _("file system") : NULL, d->replay_protect, buf, sizeof(buf));
        ui_cmp_cell_text(buf, !d->mounted, &chg->drive[FDC_DROW_READONLY][i],
                         (d->readonly ? 1u : 0u) | (d->user_readonly ? 2u : 0u) | (d->fs_readonly ? 4u : 0u) | (d->replay_protect ? 8u : 0u));
    }

    ui_cmp_divider();
    ui_cmp_row(_("Geometry"));
    chip_tooltip(NULL, "geometry.tracks, geometry.sides");
    for (unsigned i = 0; i < FDC_NUM_DRIVES; i++)
    {
        const st_FDC_VIEW_DRIVE *d = &v->drive[i];
        if (!d->geometry_valid)
        {
            ui_cmp_cell_text("-", true, &chg->drive[FDC_DROW_GEOMETRY][i], UINT64_MAX);
            continue;
        }
        snprintf(buf, sizeof(buf), _("%u tracks, %u sides"), d->tracks, d->sides);
        ui_cmp_cell_text(buf, false, &chg->drive[FDC_DROW_GEOMETRY][i], ((uint64_t)d->tracks << 8) | d->sides);
    }

    ui_cmp_row(_("Total tracks"));
    chip_tooltip(NULL, "geometry.total_tracks");
    for (unsigned i = 0; i < FDC_NUM_DRIVES; i++)
    {
        const st_FDC_VIEW_DRIVE *d = &v->drive[i];
        if (!d->geometry_valid)
        {
            ui_cmp_cell_text("-", true, &chg->drive[FDC_DROW_TOTAL_TRACKS][i], UINT64_MAX);
            continue;
        }
        snprintf(buf, sizeof(buf), "%u", d->total_tracks);
        ui_cmp_cell_text(buf, false, &chg->drive[FDC_DROW_TOTAL_TRACKS][i], d->total_tracks);
    }

    ui_cmp_row(_("Image size"));
    chip_tooltip(NULL, "geometry.image_size");
    for (unsigned i = 0; i < FDC_NUM_DRIVES; i++)
    {
        const st_FDC_VIEW_DRIVE *d = &v->drive[i];
        if (!d->geometry_valid)
        {
            ui_cmp_cell_text("-", true, &chg->drive[FDC_DROW_IMAGE_SIZE][i], UINT64_MAX);
            continue;
        }
        snprintf(buf, sizeof(buf), "%u B", d->image_size);
        ui_cmp_cell_text(buf, false, &chg->drive[FDC_DROW_IMAGE_SIZE][i], d->image_size);
    }

    ui_cmp_table_end();
}

/**
 * @brief Tělo záložky jednoho řadiče: dva sloupce (registry, stav) a pod nimi tabulka mechanik.
 *
 * Sloupce jsou vnořená okna s výškou podle obsahu: seznam registrů kreslí do
 * vlastních vrstev a nesmí ležet v tabulce ImGui.
 *
 * @param v   Kopie stavu řadiče.
 * @param chg Paměť zvýraznění změn řadiče.
 */
static void render_fdc_controller(const st_FDC_VIEW *v, st_FDC_CHG *chg)
{
    const float avail = floorf(ImGui::GetContentRegionAvail().x);
    const float gap = floorf(ui_px(UI_GROUP_GAP + UI_ROW_GAP));
    const float left_w = floorf((avail - gap) * FDC_LEFT_FRAC);
    const float right_w = avail - gap - left_w;
    const ImGuiChildFlags child_flags = ImGuiChildFlags_AutoResizeY;
    const ImGuiWindowFlags win_flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    if (ImGui::BeginChild("fdc_left", ImVec2(left_w, 0.0f), child_flags, win_flags)) render_fdc_registers(v, chg);
    ImGui::EndChild();
    ImGui::SameLine(0.0f, gap);
    if (ImGui::BeginChild("fdc_right", ImVec2(right_w, 0.0f), child_flags, win_flags)) render_fdc_state(v, chg);
    ImGui::EndChild();
    ImGui::PopStyleVar();

    ui_gap(UI_ROW_GAP);
    render_fdc_drives(v, chg);
}

/**
 * @brief Příznak připojení řadiče vpravo v řadě záložek.
 *
 * Kreslí jen do seznamu kreslení okna (kontrolka a text), rozvržení okna
 * nemění. Stav je poznat i bez barvy: text "Connected" / "Not connected"
 * a plná nebo dutá kontrolka.
 *
 * @param row_pos   Levý horní roh řady záložek.
 * @param right     Pravá hrana obsahu okna.
 * @param connected Stav připojení zobrazeného řadiče.
 */
static void render_fdc_connected(ImVec2 row_pos, float right, bool connected)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    const char *text = connected ? _("Connected") : _("Not connected");
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    const ImVec2 ts = ImGui::CalcTextSize(text, NULL, false);
    const float d = floorf(ui_px(UI_FLAG_LED));
    const float inner = floorf(ui_px(6.0f));
    const float row_h = floorf(ui_px(UI_TAB_H));
    const float x = floorf(right - ts.x - inner - d);
    const float ty = floorf(row_pos.y + (row_h - ts.y) * 0.5f);
    const ImVec2 c(x + d * 0.5f, floorf(row_pos.y + row_h * 0.5f));
    ImDrawList *dl = window->DrawList;
    if (connected)
    {
        dl->AddCircleFilled(c, d * 0.5f, ui_col(UI_COL_GREEN));
    }
    else
    {
        float t = floorf(ui_px(1.0f));
        if (t < 1.0f) t = 1.0f;
        dl->AddCircle(c, d * 0.5f - t * 0.5f, ui_col(UI_COL_TEXT_SECONDARY), 0, t);
    }
    dl->AddText(ImVec2(x + d + inner, ty), ui_col(connected ? UI_COL_TEXT : UI_COL_TEXT_SECONDARY), text);
    ImGui::PopFont();
}

#endif /* CFG_HWEXT_HAVE_FDC */

/**
 * @brief Okno FDC State: záložky řadičů FDC0 / FDC1 se stavem čipu a mechanik.
 *
 * Okno má pevnou šířku FDC_WINDOW_W a výšku podle obsahu (obě záložky jsou
 * stejně vysoké). Stav obou řadičů se jednou za snímek zkopíruje pod zámkem
 * stavu zařízení (fdc_view_fill()); kreslí se z kopie. V buildu bez
 * `CFG_HWEXT_HAVE_FDC` funkce nic nedělá.
 *
 * @param p_open Příznak otevření okna; křížek a Esc ho nastaví na false. Nesmí být NULL.
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
void imgui_fdc_state_window(bool *p_open)
{
#if CFG_HWEXT_HAVE_FDC

    const st_UI_WINDOW_SPEC win_spec = { _("FDC State"), "FDC State##FDC State", FDC_WINDOW_W, 0.0f, FDC_WINDOW_W, 0.0f,
                                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize, UI_WINDOW_PLACE_PORTRAIT,
                                         UI_WINDOW_KIND_FORM };
    if (ui_window_begin(&win_spec, p_open))
    {
        const bool do_close = ui_window_escape_pressed();
        if (ui_change_frame_gap(&s_last_frame)) memset(s_chg, 0, sizeof(s_chg));

        /* jedna kopie obou řadičů za snímek: záložky se kreslí obě (nevybraná skrytě kvůli změření) */
        static st_FDC_VIEW view[FDC_INSTANCE_COUNT];
        fdc_view_fill(view);

        const ImVec2 row_pos = ImGui::GetCursorScreenPos();
        const float right = row_pos.x + floorf(ImGui::GetContentRegionAvail().x);
        unsigned shown = FDC0;
        if (ui_tabs_begin("fdc_state_tabs"))
        {
            for (unsigned n = 0; n < FDC_INSTANCE_COUNT; n++)
            {
                const char *tab_label = (n == FDC0) ? _L("FDC0 (standard)") : _L("FDC1 (secondary)");
                if (!ui_tab(tab_label)) continue;
                ui_tabs_body_begin(n == FDC0 ? "fdc0" : "fdc1");
                if (!ui_tabs_body_hidden()) shown = n;
                render_fdc_controller(&view[n], &s_chg[n]);
                ui_tabs_body_end();
            }
            ui_tabs_end();
        }
        render_fdc_connected(row_pos, right, view[shown].connected);

        if (do_close) *p_open = false;
    }
    ui_window_end();
#else
    (void)p_open;
#endif
}
