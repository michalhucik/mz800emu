/**
 * @file ide8_window.cpp
 * @brief Debugger: okno stavu řadiče IDE8 (IDE8 State).
 *
 * Živý pohled na stav řadiče IDE8 (osmibitové rozhraní IDE / ATA pro dva
 * pevné disky), obnovovaný každý snímek:
 *   - pruh řadiče: vybraná jednotka a společné registry (počet sektorů,
 *     sektor, cylindr, jednotka / hlava, features);
 *   - dva pásy stavového registru vedle sebe (Master, Slave) s osmi
 *     pojmenovanými bity IDE8_STS_*; pás nepřipojené jednotky je zašedlý;
 *   - porovnávací tabulka Master / Slave: připojení, soubor obrazu, ochrana,
 *     geometrie, kapacita, poslední příkaz, adresování, šířka datové
 *     sběrnice, současný blok, poloha v sektoru a zbývající sektory.
 *
 * Bez vedlejších účinků: jen čte `g_ide8` pod device_state_lock(), protože cesty
 * obrazů emu vlákno při výměně uvolňuje. Hodnota, která se změnila po klidu, je
 * UI_CHANGE_HOLD_S jantarová. Řádky nesou lidské popisky; název pole
 * struktury je v bublině.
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
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "i18n.h"

#include "mzarch/mzarch_config.h"

#include "ui-imgui/debugger/chip_window_helpers.h"

#if CFG_HWEXT_HAVE_IDE8
#include "hw-generic/ide8/ide8.h"
#include "device_request.h"
#endif

extern "C"
{
    void imgui_ide8_state_window(bool *p_open);
}

#if CFG_HWEXT_HAVE_IDE8

/** @brief Logická šířka okna IDE8 State. */
#define IDE8_WINDOW_W 860.0f
/** @brief Průhlednost pásu stavu nepřipojené jednotky. */
#define IDE8_DISCONNECTED_ALPHA 0.6f

/** @brief Řádky porovnávací tabulky, které mají paměť zvýraznění změny. */
enum en_IDE8_ROW
{
    IDE8_ROW_CONNECTED = 0, /**< Connected */
    IDE8_ROW_FILE,          /**< File */
    IDE8_ROW_PROTECTION,    /**< Read-only */
    IDE8_ROW_GEOMETRY,      /**< Geometry C/H/S */
    IDE8_ROW_TOTAL,         /**< Total sectors */
    IDE8_ROW_CMD,           /**< Last command */
    IDE8_ROW_ADDRESSING,    /**< Addressing */
    IDE8_ROW_BUSMODE,       /**< Data bus */
    IDE8_ROW_BLOCK,         /**< Current block */
    IDE8_ROW_DATA_POS,      /**< Position in sector */
    IDE8_ROW_SECTORS,       /**< Sectors remaining */
    IDE8_ROW_COUNT
};

/**
 * @brief Paměť zvýraznění změn okna.
 *
 * Nuluje se, když se okno minulý snímek nekreslilo (po otevření začíná bez historie).
 */
static struct
{
    st_UI_CHANGE selected;                             /**< vybraná jednotka */
    st_UI_CHANGE reg[5];                               /**< registry řadiče v pořadí pruhu */
    st_UI_CHANGE status[IDE8_DRIVES_COUNT];            /**< stavové registry jednotek */
    st_UI_CHANGE cell[IDE8_ROW_COUNT][IDE8_DRIVES_COUNT]; /**< buňky tabulky */
} s_chg;

/** @brief Číslo snímku, ve kterém se okno naposledy kreslilo. */
static int s_last_frame = -100;

/**
 * @brief Jméno příkazu podle výčtu en_IDE8_CMD (bez předpony IDE8_CMD_); nepřekládá se.
 * @param cmd Poslední příkaz jednotky.
 * @return Statický řetězec; pro neznámou hodnotu "?".
 */
static const char *ide8_cmd_str(en_IDE8_CMD cmd)
{
    switch (cmd)
    {
        case IDE8_CMD_NONE:
            return "NONE";
        case IDE8_CMD_RESET:
            return "RESET";
        case IDE8_CMD_SECTOR_READ:
            return "SECTOR_READ";
        case IDE8_CMD_SECTOR_WRITE:
            return "SECTOR_WRITE";
        case IDE8_CMD_SET_FEATURES:
            return "SET_FEATURES";
        default:
            return "?";
    }
}

/**
 * @brief Pruh řadiče: vybraná jednotka a společné registry.
 */
static void render_ide8_controller(void)
{
    const bool slave = g_ide8.selected == IDE8_DRIVE_SLAVE;
    ui_strip_begin();
    ui_strip_text(_("Selected drive"), slave ? "SLAVE" : "MASTER", true, UI_STATUS_REC, &s_chg.selected, slave ? 1u : 0u);
    chip_tooltip(NULL, "selected");
    ui_strip_hex(_("Sector count"), g_ide8.regSECTOR_COUNT, 2, &s_chg.reg[0]);
    chip_tooltip(NULL, "regSECTOR_COUNT");
    ui_strip_hex(_("Sector number"), g_ide8.regSECTOR, 2, &s_chg.reg[1]);
    chip_tooltip(NULL, "regSECTOR");
    ui_strip_hex(_("Cylinder"), g_ide8.regCYLINDER, 4, &s_chg.reg[2]);
    chip_tooltip(NULL, "regCYLINDER");
    ui_strip_hex(_("Drive / head"), g_ide8.regHEAD, 2, &s_chg.reg[3]);
    chip_tooltip(NULL, "regHEAD");
    ui_strip_hex(_("Features"), g_ide8.regFEATURES, 2, &s_chg.reg[4]);
    chip_tooltip(NULL, "regFEATURES");
    ui_strip_end();
}

/**
 * @brief Pás stavového registru jedné jednotky.
 *
 * Popisky nad buňkami jsou zkrácená jména bitů IDE8_STS_* (ide8.h), aby se
 * dva pásy vešly vedle sebe; celá jména jsou v bublině pásu. Pás nepřipojené
 * jednotky se kreslí zašedle.
 *
 * @param drive Jednotka (`&g_ide8.drive[i]`); nesmí být NULL.
 * @param name  Přeložené jméno pásu ("Master" / "Slave").
 * @param chg   Paměť změny stavového registru.
 */
static void render_ide8_status(const st_IDE8_DRIVE *drive, const char *name, st_UI_CHANGE *chg)
{
    /* bit 7 až bit 0: BUSY, READY, WRERROR, SEEKOK, DRQ, CORRECTED, INDEX, ERROR */
    static const char *const captions[8] = {"BSY", "RDY", "WRE", "SKO", "DRQ", "COR", "IDX", "ERR"};
    const bool connected = drive->connected == IDE8_STATE_CONNECTED;

    if (!connected) ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * IDE8_DISCONNECTED_ALPHA);
    ui_reg_band_begin(name, _("status"));
    ui_reg_band_value_ex(drive->status, 8, chg, captions, 0u);
    ui_reg_band_end();
    if (!connected) ImGui::PopStyleVar();
    chip_tooltip(_("Status register: bit 7 BUSY, bit 6 READY, bit 5 WRERROR, bit 4 SEEKOK, bit 3 DRQ, bit 2 CORRECTED, bit 1 INDEX, bit 0 ERROR"),
                 "status");
}

/**
 * @brief Porovnávací tabulka jednotek Master a Slave.
 *
 * Bez vedlejších účinků: čte jen `g_ide8.drive[]`. Sloupec nepřipojené
 * jednotky se kreslí vedlejší barvou.
 */
static void render_ide8_drives(void)
{
    const char *const columns[IDE8_DRIVES_COUNT] = {_("Master"), _("Slave")};
    const st_IDE8_DRIVE *const d = g_ide8.drive;
    bool off[IDE8_DRIVES_COUNT];
    char buf[96];
    for (int i = 0; i < IDE8_DRIVES_COUNT; i++) off[i] = d[i].connected != IDE8_STATE_CONNECTED;

    if (!ui_cmp_table_begin("ide8_drives", columns, IDE8_DRIVES_COUNT)) return;

    ui_cmp_row(_("Connected"));
    chip_tooltip(NULL, "connected");
    for (int i = 0; i < IDE8_DRIVES_COUNT; i++) ui_cmp_cell_flag(!off[i], &s_chg.cell[IDE8_ROW_CONNECTED][i]);

    ui_cmp_row(_("Image file"));
    chip_tooltip(NULL, "image_path, filepath");
    for (int i = 0; i < IDE8_DRIVES_COUNT; i++)
    {
        const char *path = d[i].image_path ? d[i].image_path : d[i].filepath;
        if (path && path[0]) ui_cmp_cell_path(path, off[i]);
        else ui_cmp_cell_text("-", true, NULL, 0);
    }

    ui_cmp_row(_("File"));
    chip_tooltip(NULL, "fp");
    for (int i = 0; i < IDE8_DRIVES_COUNT; i++)
    {
        const bool open = d[i].fp != NULL;
        ui_cmp_cell_text(open ? _("open") : _("closed"), off[i] || !open, &s_chg.cell[IDE8_ROW_FILE][i], open ? 1u : 0u);
    }

    ui_cmp_row(_("Read-only"));
    chip_tooltip(_("Effective write protection and its reason; a write command then ends with an error"), "readonly, in_use, replay_protect");
    for (int i = 0; i < IDE8_DRIVES_COUNT; i++)
    {
        st_UI_CHANGE *chg = &s_chg.cell[IDE8_ROW_PROTECTION][i];
        if (!d[i].fp) ui_cmp_cell_text("-", true, chg, 0);
        else if (!ide8_drive_is_readonly(&d[i])) ui_cmp_cell_text(_("no"), false, chg, 1);
        else
        {
            const char *own = !d[i].readonly ? NULL : d[i].in_use ? _("file in use") : _("file system");
            chip_protection_text(true, own, NULL, d[i].replay_protect != 0, buf, sizeof(buf));
            ui_cmp_cell_text(buf, false, chg, 2u + d[i].in_use + (d[i].readonly ? 2u : 0u) + (d[i].replay_protect ? 4u : 0u));
        }
    }

    ui_cmp_row(_("Geometry C/H/S"));
    chip_tooltip(NULL, "geo_c, geo_h, geo_s");
    for (int i = 0; i < IDE8_DRIVES_COUNT; i++)
    {
        snprintf(buf, sizeof(buf), "%d / %d / %d", d[i].geo_c, d[i].geo_h, d[i].geo_s);
        ui_cmp_cell_text(buf, off[i], &s_chg.cell[IDE8_ROW_GEOMETRY][i],
                         ((uint64_t)(uint32_t)d[i].geo_c << 32) ^ ((uint64_t)(uint32_t)d[i].geo_h << 16) ^ (uint64_t)(uint32_t)d[i].geo_s);
    }

    ui_cmp_row(_("Total sectors"));
    chip_tooltip(_("Number of 512-byte sectors and the capacity"), "total_blocks");
    for (int i = 0; i < IDE8_DRIVES_COUNT; i++)
    {
        /* kapacita = total_blocks * 512 B (IDE8_SECTOR_SIZE); 64 bitů, aby součin nepřetekl */
        const uint64_t total_bytes = (uint64_t)d[i].total_blocks * (uint64_t)IDE8_SECTOR_SIZE;
        snprintf(buf, sizeof(buf), "%u (%u MB)", (unsigned)d[i].total_blocks, (unsigned)(total_bytes / (1024u * 1024u)));
        ui_cmp_cell_text(buf, off[i], &s_chg.cell[IDE8_ROW_TOTAL][i], d[i].total_blocks);
    }

    ui_cmp_divider();
    ui_cmp_row(_("Last command"));
    chip_tooltip(NULL, "cmd");
    for (int i = 0; i < IDE8_DRIVES_COUNT; i++)
        ui_cmp_cell_hex((unsigned)d[i].cmd & 0xFFu, 2, ide8_cmd_str(d[i].cmd), off[i], &s_chg.cell[IDE8_ROW_CMD][i]);

    ui_cmp_row(_("Addressing"));
    chip_tooltip(NULL, "addressing");
    for (int i = 0; i < IDE8_DRIVES_COUNT; i++)
    {
        const bool lba = d[i].addressing == IDE8_ADDRESSING_LBA;
        ui_cmp_cell_text(lba ? "LBA" : "CHS", off[i], &s_chg.cell[IDE8_ROW_ADDRESSING][i], lba ? 1u : 0u);
    }

    ui_cmp_row(_("Data bus"));
    chip_tooltip(NULL, "busmode");
    for (int i = 0; i < IDE8_DRIVES_COUNT; i++)
    {
        const bool bus8 = d[i].busmode == IDE8_BUSMODE_8;
        ui_cmp_cell_text(bus8 ? _("8-bit") : _("16-bit"), off[i], &s_chg.cell[IDE8_ROW_BUSMODE][i], bus8 ? 1u : 0u);
    }

    ui_cmp_row(_("Current block"));
    chip_tooltip(NULL, "block");
    for (int i = 0; i < IDE8_DRIVES_COUNT; i++)
    {
        snprintf(buf, sizeof(buf), "%u", (unsigned)d[i].block);
        ui_cmp_cell_hex((unsigned)d[i].block, 8, buf, off[i], &s_chg.cell[IDE8_ROW_BLOCK][i]);
    }

    ui_cmp_row(_("Position in sector"));
    chip_tooltip(_("Position in the 512-byte sector buffer"), "data_pos");
    for (int i = 0; i < IDE8_DRIVES_COUNT; i++)
    {
        snprintf(buf, sizeof(buf), "%d", d[i].data_pos);
        ui_cmp_cell_text(buf, off[i], &s_chg.cell[IDE8_ROW_DATA_POS][i], (uint64_t)(int64_t)d[i].data_pos);
    }

    ui_cmp_row(_("Sectors remaining"));
    chip_tooltip(_("Loaded from the Sector count register by a command and decremented with every transferred sector"), "sector_count");
    for (int i = 0; i < IDE8_DRIVES_COUNT; i++)
    {
        snprintf(buf, sizeof(buf), "%d", d[i].sector_count);
        ui_cmp_cell_text(buf, off[i], &s_chg.cell[IDE8_ROW_SECTORS][i], (uint64_t)(int64_t)d[i].sector_count);
    }

    ui_cmp_table_end();
}

#endif /* CFG_HWEXT_HAVE_IDE8 */

/**
 * @brief Okno IDE8 State: pruh řadiče, dva pásy stavu a porovnávací tabulka jednotek.
 *
 * Okno má pevnou šířku IDE8_WINDOW_W a výšku podle obsahu. V buildu bez
 * `CFG_HWEXT_HAVE_IDE8` funkce nic nedělá.
 *
 * @param p_open Příznak otevření okna; křížek a Esc ho nastaví na false. Nesmí být NULL.
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
void imgui_ide8_state_window(bool *p_open)
{
#if CFG_HWEXT_HAVE_IDE8

    const st_UI_WINDOW_SPEC win_spec = { _("IDE8 State"), "IDE8 State##IDE8 State", IDE8_WINDOW_W, 0.0f, IDE8_WINDOW_W, 0.0f,
                                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize, UI_WINDOW_PLACE_PORTRAIT,
                                         UI_WINDOW_KIND_FORM };
    if (ui_window_begin(&win_spec, p_open))
    {
        const bool do_close = ui_window_escape_pressed();
        if (ui_change_frame_gap(&s_last_frame)) memset(&s_chg, 0, sizeof(s_chg));

        const bool lock = !device_state_lock_held();
        if (lock) device_state_lock();
        render_ide8_controller();

        ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(floorf(ui_px(UI_ROW_GAP)), 0.0f));
        if (ImGui::BeginTable("##ide8_status", 2, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_NoPadOuterX))
        {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            render_ide8_status(&g_ide8.drive[IDE8_DRIVE_MASTER], _("Master"), &s_chg.status[IDE8_DRIVE_MASTER]);
            ImGui::TableSetColumnIndex(1);
            render_ide8_status(&g_ide8.drive[IDE8_DRIVE_SLAVE], _("Slave"), &s_chg.status[IDE8_DRIVE_SLAVE]);
            ImGui::EndTable();
        }
        ImGui::PopStyleVar();

        render_ide8_drives();
        if (lock) device_state_unlock();

        if (do_close) *p_open = false;
    }
    ui_window_end();
#else
    (void)p_open;
#endif
}
