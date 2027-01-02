/**
 * @file ramdisk_window.cpp
 * @brief Debugger: okno stavu paměťových disků (Memory Disk State).
 *
 * Živý pohled na stav všech paměťových disků emulátoru v jedné porovnávací
 * tabulce, obnovovaný každý snímek. Sloupce:
 *   - standardní ramdisk kompatibilní s MZ-1R18 (typ STD / SRAM / ROM,
 *     velikost, vybraná banka, offset, soubor zálohy),
 *   - Pezik na portech E8h až EFh - jen MZ-700 a MZ-800 (MZ-1500 tyto
 *     porty pro Pezik nemá),
 *   - Pezik na portech 68h až 6Fh.
 * Údaj, který disk nemá, má v buňce pomlčku.
 *
 * Bez vedlejších účinků: jen čte `g_ramdisk`, bez zámku (skaláry a ukazatel
 * na cestu k souboru, stejně jako dřív). Hodnota, která se změnila po klidu,
 * je UI_CHANGE_HOLD_S jantarová. Řádky nesou lidské popisky; název pole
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
#include <stdio.h>
#include <string.h>

#include "i18n.h"

#include "mzarch/mzarch_config.h"

#include "ui-imgui/debugger/chip_window_helpers.h"

#if CFG_HWEXT_HAVE_RAMDISK
#include "hw-generic/ramdisk/ramdisk.h"
#endif
#if MZARCH == 800
#include "hw-generic/ramdisk/rrd.h"
#endif

extern "C"
{
    void imgui_ramdisk_state_window(bool *p_open);
}

#if CFG_HWEXT_HAVE_RAMDISK

#if MZARCH != 1500
/** @brief Počet sloupců tabulky: standardní ramdisk a dva Peziky. */
#define RAMDISK_COLUMNS 3
/** @brief Logická šířka okna Memory Disk State. */
#define RAMDISK_WINDOW_W 760.0f
#else
/** @brief Počet sloupců tabulky: standardní ramdisk a Pezik 68h (MZ-1500 Pezik na E8h nemá). */
#define RAMDISK_COLUMNS 2
/** @brief Logická šířka okna Memory Disk State. */
#define RAMDISK_WINDOW_W 580.0f
#endif

/** @brief Počet bank Peziku (pevná velikost 8 x 64 KB). */
#define RAMDISK_PEZIK_BANKS 8u

/** @brief Řádky tabulky, které mají paměť zvýraznění změny. */
enum en_RAMDISK_ROW
{
    RAMDISK_ROW_CONNECTED = 0, /**< Connected */
    RAMDISK_ROW_TYPE,          /**< Type */
    RAMDISK_ROW_BANKMASK,      /**< Bank mask */
    RAMDISK_ROW_SIZE,          /**< Size */
    RAMDISK_ROW_BANK,          /**< Bank */
    RAMDISK_ROW_OFFSET,        /**< Offset */
    RAMDISK_ROW_LATCH,         /**< Address latch */
    RAMDISK_ROW_PORTMASK,      /**< Enabled ports */
    RAMDISK_ROW_BACKUPED,      /**< Backed by file */
    RAMDISK_ROW_MEMORY,        /**< Buffer */
    RAMDISK_ROW_COUNT
};

/**
 * @brief Paměť zvýraznění změn okna (řádek x sloupec).
 *
 * Nuluje se, když se okno minulý snímek nekreslilo (po otevření začíná bez historie).
 */
static st_UI_CHANGE s_chg[RAMDISK_ROW_COUNT][RAMDISK_COLUMNS];

/** @brief Číslo snímku, ve kterém se okno naposledy kreslilo. */
static int s_last_frame = -100;

/**
 * @brief Index Peziku pro sloupec tabulky.
 * @param col Sloupec 1 až RAMDISK_COLUMNS - 1 (sloupec 0 je standardní ramdisk).
 * @return RAMDISK_PEZIK_E8 nebo RAMDISK_PEZIK_68.
 */
static int ramdisk_col_pezik(int col)
{
#if MZARCH != 1500
    return (col == 1) ? RAMDISK_PEZIK_E8 : RAMDISK_PEZIK_68;
#else
    (void)col;
    return RAMDISK_PEZIK_68;
#endif
}

/**
 * @brief Přeložený text typu standardního ramdisku.
 * @param t Hodnota `g_ramdisk.std.type`.
 * @return Přeložený text; pro neznámou hodnotu "?".
 */
static const char *ramdisk_std_type_text(en_RAMDISK_TYPE t)
{
    switch (t)
    {
        case RAMDISK_TYPE_STD:
            return _("STD (volatile)");
        case RAMDISK_TYPE_SRAM:
            return _("SRAM (backed)");
        case RAMDISK_TYPE_ROM:
            return _("ROM (read-only)");
        default:
            return "?";
    }
}

/**
 * @brief Složí text velikosti disku z počtu bank po 64 KB, např. "16 x 64 KB = 1 MB".
 * @param[out] buf   Výstupní text, vždy ukončený nulou.
 * @param      size  Velikost výstupu v bajtech (> 0).
 * @param      banks Počet bank.
 * @param      fixed true = velikost je pevná (Pezik); text to uvede v závorce.
 */
static void ramdisk_size_text(char *buf, size_t size, unsigned banks, bool fixed)
{
    const unsigned long total_kb = (unsigned long)banks * 64ul;
    char total[32];
    if (total_kb >= 1024ul) snprintf(total, sizeof(total), "%lu MB", total_kb / 1024ul);
    else snprintf(total, sizeof(total), "%lu KB", total_kb);
    if (fixed) snprintf(buf, size, "%u x 64 KB = %s (%s)", banks, total, _("fixed"));
    else snprintf(buf, size, "%u x 64 KB = %s", banks, total);
}

/**
 * @brief Buňka s pomlčkou: údaj, který disk tohoto sloupce nemá.
 */
static void cell_na(void)
{
    ui_cmp_cell_text("-", true, NULL, 0);
}

/**
 * @brief Porovnávací tabulka paměťových disků.
 *
 * Bez vedlejších účinků: čte jen `g_ramdisk`.
 */
static void render_ramdisk_table(void)
{
    /* MZ-1R18 na sběrnici: aktivní médium (overlay karty, jinak uživatelské; E23) */
    const st_RAMDISKMEDIUM *r = ramdisk_std_active();
    const st_RAMDISKSTD *a = &g_ramdisk.std;
#if MZARCH != 1500
    const char *const columns[RAMDISK_COLUMNS] = {_("MZ-1R18 (Standard)"), _("Pezik 0xE8 - 0xEF"), _("Pezik 0x68 - 0x6F")};
#else
    const char *const columns[RAMDISK_COLUMNS] = {_("MZ-1R18 (Standard)"), _("Pezik 0x68 - 0x6F")};
#endif
    char buf[96];

    if (!ui_cmp_table_begin("ramdisk", columns, RAMDISK_COLUMNS)) return;

    ui_cmp_row(_("Connected"));
    chip_tooltip(NULL, "connected");
    ui_cmp_cell_flag(r->connected == RAMDISK_CONNECTED, &s_chg[RAMDISK_ROW_CONNECTED][0]);
    for (int c = 1; c < RAMDISK_COLUMNS; c++)
        ui_cmp_cell_flag(g_ramdisk.pezik[ramdisk_col_pezik(c)].connected == RAMDISK_CONNECTED, &s_chg[RAMDISK_ROW_CONNECTED][c]);

    ui_cmp_row(_("Type"));
    chip_tooltip(NULL, "std.type");
    ui_cmp_cell_text(ramdisk_std_type_text(r->type), false, &s_chg[RAMDISK_ROW_TYPE][0], (uint64_t)r->type);
    for (int c = 1; c < RAMDISK_COLUMNS; c++) cell_na();

    ui_cmp_row(_("Bank mask"));
    chip_tooltip(_("Mask of the bank number; the number of banks is the mask plus one"), "std.size");
    ui_cmp_cell_hex((unsigned)r->size, 2, NULL, false, &s_chg[RAMDISK_ROW_BANKMASK][0]);
    for (int c = 1; c < RAMDISK_COLUMNS; c++) cell_na();

    ui_cmp_row(_("Size"));
    chip_tooltip(_("Number of banks x bank size"), "std.size");
    ramdisk_size_text(buf, sizeof(buf), (unsigned)r->size + 1u, false);
    ui_cmp_cell_text(buf, false, &s_chg[RAMDISK_ROW_SIZE][0], (uint64_t)r->size);
    ramdisk_size_text(buf, sizeof(buf), RAMDISK_PEZIK_BANKS, true);
    for (int c = 1; c < RAMDISK_COLUMNS; c++) ui_cmp_cell_text(buf, false, NULL, 0);

    ui_cmp_divider();
    ui_cmp_row(_("Bank"));
    chip_tooltip(NULL, "std.bank");
    ui_cmp_cell_hexdec(a->bank, 2, &s_chg[RAMDISK_ROW_BANK][0]);
    for (int c = 1; c < RAMDISK_COLUMNS; c++) cell_na();

    ui_cmp_row(_("Offset"));
    chip_tooltip(NULL, "std.offset");
    ui_cmp_cell_hexdec(a->offset, 4, &s_chg[RAMDISK_ROW_OFFSET][0]);
    for (int c = 1; c < RAMDISK_COLUMNS; c++) cell_na();

    ui_cmp_row(_("Address latch"));
    chip_tooltip(NULL, "pezik[].latch");
    cell_na();
    for (int c = 1; c < RAMDISK_COLUMNS; c++)
        ui_cmp_cell_hex(g_ramdisk.pezik[ramdisk_col_pezik(c)].latch, 4, NULL, false, &s_chg[RAMDISK_ROW_LATCH][c]);

    ui_cmp_row(_("Enabled ports"));
    chip_tooltip(_("Port mask: bit n enables the port base + n"), "pezik[].portmask");
    cell_na();
    for (int c = 1; c < RAMDISK_COLUMNS; c++)
        ui_cmp_cell_hex(g_ramdisk.pezik[ramdisk_col_pezik(c)].portmask & 0xFFu, 2, NULL, false, &s_chg[RAMDISK_ROW_PORTMASK][c]);

    ui_cmp_divider();
    ui_cmp_row(_("Backed by file"));
    chip_tooltip(NULL, "pezik[].backuped");
    cell_na();
    for (int c = 1; c < RAMDISK_COLUMNS; c++)
        ui_cmp_cell_flag(g_ramdisk.pezik[ramdisk_col_pezik(c)].backuped == PEZIK_BACKUPED_YES, &s_chg[RAMDISK_ROW_BACKUPED][c]);

    ui_cmp_row(_("Backup file"));
    chip_tooltip(NULL, "filepath");
    for (int c = 0; c < RAMDISK_COLUMNS; c++)
    {
        const char *fp = (c == 0) ? (a->ext_filepath ? a->ext_filepath : a->filepath) : g_ramdisk.pezik[ramdisk_col_pezik(c)].filepath;
        if (fp && fp[0]) ui_cmp_cell_path(fp, false);
        else cell_na();
    }

    ui_cmp_row(_("Buffer"));
    chip_tooltip(NULL, "memory");
    for (int c = 0; c < RAMDISK_COLUMNS; c++)
    {
        const bool allocated = ((c == 0) ? r->memory : g_ramdisk.pezik[ramdisk_col_pezik(c)].memory) != NULL;
        ui_cmp_cell_text(allocated ? _("allocated") : _("none"), !allocated, &s_chg[RAMDISK_ROW_MEMORY][c], allocated ? 1u : 0u);
    }

    ui_cmp_table_end();
}

#if MZARCH == 800
static void render_rrd_table()
{
    const char *const columns[] = {"RRD 1.1"};
    if (!ui_cmp_table_begin("rrd_state", columns, 1)) return;

    ui_cmp_row(_("Connected"));
    ui_cmp_cell_flag(g_rrd.image != nullptr, nullptr);
    if (!g_rrd.image) {
        ui_cmp_table_end();
        return;
    }

    char buf[96];
    const unsigned base = (g_rrd.config.group << 5) | 8u;
    if (g_rrd.config.options & RRD_ALIAS_A4)
        snprintf(buf, sizeof(buf), "%02X–%02X / %02X–%02X", base, base + 3, base + 16, base + 19);
    else
        snprintf(buf, sizeof(buf), "%02X–%02X", base, base + 3);
    ui_cmp_row(_("Enabled ports"));
    ui_cmp_cell_text(buf, false, nullptr, 0);

    ui_cmp_row(_("Address counter"));
    ui_cmp_cell_hexdec(g_rrd.counter, 5, nullptr);
    ui_cmp_row(_("Page latch"));
    ui_cmp_cell_hex(g_rrd.latch, 1, nullptr, false, nullptr);

    ui_cmp_row(_("Selected chip"));
    const int chip = rrd_chip(&g_rrd);
    if (chip >= 0) {
        snprintf(buf, sizeof(buf), "IC%d (%s)", 10 + chip, chip == 3 ? "Flash" : "SRAM");
        ui_cmp_cell_text(buf, false, nullptr, 0);
    } else cell_na();

    ui_cmp_row(_("Chip select mapping"));
    const char *const outputs[] = {"Y0", "Y1", "Y2", "Y3", "–"};
    snprintf(buf, sizeof(buf), "IC10 %s   IC11 %s   IC12 %s   IC13 %s",
             outputs[g_rrd.config.select[0]], outputs[g_rrd.config.select[1]],
             outputs[g_rrd.config.select[2]], outputs[g_rrd.config.select[3]]);
    ui_cmp_cell_text(buf, false, nullptr, 0);

    ui_cmp_row(_("Logical bank / Chip offset"));
    const unsigned page = g_rrd.latch ^ !!(g_rrd.config.options & RRD_INVERT_LATCH);
    snprintf(buf, sizeof(buf), "%02X / %05X", (page << 4) | (g_rrd.counter >> 16),
             g_rrd.counter & (RRD_CHIP_SIZE - 1));
    ui_cmp_cell_text(buf, false, nullptr, 0);
    ui_cmp_row("Flash");
    const rrd_flash_profile &flash = rrd_flash_profiles[g_rrd.config.flash_type];
    if (g_rrd.config.select[3] < 4) {
        snprintf(buf, sizeof(buf), "%s %s  %02X/%02X  %u × %u KiB", flash.manufacturer, flash.model,
                 flash.manufacturer_id, flash.device_id, RRD_CHIP_SIZE / flash.sector_size, flash.sector_size / 1024);
        ui_cmp_cell_text(buf, false, nullptr, 0);
        ui_cmp_row(_("Flash operation"));
        const char *operation = g_rrd.program_ticks ? _("Programming") : g_rrd.erase_suspended ? _("Suspended") :
            g_rrd.erase_window ? _("Selecting erase sectors") : rrd_erasing(&g_rrd) ? _("Erasing") :
            g_rrd.program_error ? _("Program error") : g_rrd.flash_seq == RRD_FLASH_ID ? _("Reading ID") : _("Ready");
        const unsigned ticks = g_rrd.program_ticks ? g_rrd.program_ticks : g_rrd.erase_ticks + g_rrd.erase_window;
        snprintf(buf, sizeof(buf), "%s  %u T", operation, ticks);
        ui_cmp_cell_text(buf, false, nullptr, 0);
    } else cell_na();
    ui_cmp_row(_("Write-protected"));
    ui_cmp_cell_flag(g_rrd.readonly, nullptr);
    ui_cmp_row(_("Modified chip mask"));
    ui_cmp_cell_hex(g_rrd.dirty, 1, nullptr, false, nullptr);
    ui_cmp_row(_("Backup file"));
    if (rrd_path()[0]) ui_cmp_cell_path(rrd_path(), false);
    else cell_na();

    ui_cmp_table_end();
}
#endif

#endif /* CFG_HWEXT_HAVE_RAMDISK */

/**
 * @brief Okno Memory Disk State: porovnávací tabulka paměťových disků.
 *
 * Okno má pevnou šířku RAMDISK_WINDOW_W a výšku podle obsahu. V buildu bez
 * `CFG_HWEXT_HAVE_RAMDISK` funkce nic nedělá.
 *
 * @param p_open Příznak otevření okna; křížek a Esc ho nastaví na false. Nesmí být NULL.
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
void imgui_ramdisk_state_window(bool *p_open)
{
#if CFG_HWEXT_HAVE_RAMDISK

    const st_UI_WINDOW_SPEC win_spec = { _("Memory Disk State"), "Memory Disk State##Memory Disk State", RAMDISK_WINDOW_W, 0.0f,
                                         RAMDISK_WINDOW_W, 0.0f, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize,
                                         UI_WINDOW_PLACE_PORTRAIT, UI_WINDOW_KIND_FORM };
    if (ui_window_begin(&win_spec, p_open))
    {
        const bool do_close = ui_window_escape_pressed();
        if (ui_change_frame_gap(&s_last_frame)) memset(s_chg, 0, sizeof(s_chg));

        render_ramdisk_table();
#if MZARCH == 800
        render_rrd_table();
#endif

        if (do_close) *p_open = false;
    }
    ui_window_end();
#else
    (void)p_open;
#endif
}
