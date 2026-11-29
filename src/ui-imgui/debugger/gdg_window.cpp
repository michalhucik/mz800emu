/**
 * @file gdg_window.cpp
 * @brief Debugger: okno stavu GDG - společná část pro všechny stroje.
 *
 * Zde je vstupní bod `imgui_gdg_state_window()`: otevře okno (titulek
 * a stabilní ID "GDGState"), tělo předá části podle stroje a nabízí jí
 * společný oddíl Raster (gdg_window_render_raster()): řádek paprsku, takt
 * ve snímku, počet snímků, délka řádku, na MZ-800 bit CKSW, zatemnění,
 * synchronizace, Tempo a dělič CTC0.
 *
 * Část podle stroje:
 *  - MZARCH == 800  -> `gdg_window_render_mz800()` z `gdg_window_mz800.cpp`
 *  - MZARCH == 700  -> `gdg_window_render_mz700()` z `gdg_window_mz700.cpp`
 *  - MZARCH == 1500 -> `gdg_window_render_mz1500()` z `gdg_window_mz1500.cpp`
 *
 * Bez vedlejších účinků (jako okna CTC, PPI, PIO a PSG): okno stav GDG jen
 * čte přes zrcadlové funkce, nic nezapisuje a emulaci nekrokuje.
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

#include "i18n.h"

#include "mzarch/mzarch_config.h"

#include "ui-imgui/debugger/chip_window_helpers.h"
#include "ui-imgui/debugger/gdg_window.h"

#include <inttypes.h>
#include <stdio.h>

extern "C"
{
#include "emulator/mzarch/gdg_raster_snapshot.h"
}

extern "C"
{
    void imgui_gdg_state_window(bool *p_open);
}

/* ---- Části podle stroje ------------------------------------------------ */

#if MZARCH == 800
extern void gdg_window_render_mz800(void);
/** @brief Logická šířka okna GDG State (dva sloupce oddílů). */
#define GDG_WINDOW_W 720.0f
#elif MZARCH == 700
extern void gdg_window_render_mz700(void);
/** @brief Logická šířka okna GDG State (jen oddíl Raster). */
#define GDG_WINDOW_W 360.0f
#elif MZARCH == 1500
extern void gdg_window_render_mz1500(void);
/** @brief Logická šířka okna GDG State (dva sloupce oddílů). */
#define GDG_WINDOW_W 720.0f
#else
#error "gdg_window.cpp: unsupported MZARCH (expected 700, 800 or 1500)"
#endif

/**
 * @brief Řádek tabulky rastru s číselnou hodnotou.
 * @param name     Přeložené jméno.
 * @param tip      Přeložený text bubliny; smí být NULL.
 * @param internal Název pole kopie rastru (do bubliny).
 * @param value    Hodnota.
 */
static void raster_number(const char *name, const char *tip, const char *internal, uint64_t value)
{
    char buf[32];
    ui_kv_row(name);
    chip_tooltip(tip, internal);
    snprintf(buf, sizeof(buf), "%" PRIu64, value);
    ui_kv_text(buf, false, NULL, 0);
}

/**
 * @brief Řádek tabulky rastru s příznakem.
 * @param name     Jméno signálu.
 * @param tip      Přeložený text bubliny; smí být NULL.
 * @param internal Název pole kopie rastru (do bubliny).
 * @param on       Stav signálu.
 */
static void raster_flag(const char *name, const char *tip, const char *internal, bool on)
{
    ui_kv_row(name);
    chip_tooltip(tip, internal);
    ui_flag(on);
}

void gdg_window_render_raster(int cksw)
{
    st_GDG_RASTER_SNAPSHOT snap;
    gdg_mirror_raster_snapshot(&snap);

    ui_chip_section(_("Raster"));
    if (!ui_kv_table_begin("gdg_raster")) return;

    /* Poloha paprsku ve snímku. screen_ticks se po každém dokončeném snímku
     * zmenší o délku snímku, hodnota je tedy vztažená k současnému snímku. */
    raster_number(_("Scanline"), NULL, "beam_row", snap.beam_row);
    raster_number(_("Tick in frame"), _("Pixel clock ticks since the start of the current frame."), "screen_ticks", snap.screen_ticks);
    /* čítač snímků; zda ho nuluje reset stroje, je [neověřeno] (dřívější komentář okna tvrdil, že ne,
     * hlavičky zrcadla říkají "od resetu") */
    raster_number(_("Frames"), _("Frame counter (VBLN count)."), "screens_done", snap.screens_done);

    /* Délka aktuálního řádku (gdg_raster_snapshot.h, pole line_ticks): VIDEO_SCREEN_WIDTH, na MZ-800
     * o 16 pxCLK méně, když řádek zkrátil bit CKSW. Pole plní všechny tři stroje. Jednotka pxCLK se
     * nepřekládá. */
    {
        char buf[32];
        ui_kv_row(_("Line length"));
#if MZARCH == 800
        chip_tooltip(_("Length of the current line in pixel clock ticks. It is 16 less when the CKSW bit has shortened the line (from "
                       "the moment the chip samples the bit at column 790 until the end of the line)."),
                     "line_ticks");
#else
        chip_tooltip(_("Length of the current line in pixel clock ticks."), "line_ticks");
#endif
        snprintf(buf, sizeof(buf), "%u pxCLK", (unsigned) snap.line_ticks);
        ui_kv_text(buf, false, NULL, 0);
    }
    /* Bit CKSW je registr jen MZ-800 (mz800_gdg.h, pole cksw); stroj bez něj předává zápornou hodnotu. */
    if (cksw >= 0)
    {
        raster_flag("CKSW",
                    _("CKSW (Superimpose) bit: written by bit 7 of port 0xCF07 (MZ notation), readable in bit 2 of the status register. While it is "
                      "1, a line is 16 pixel clock ticks shorter; the chip samples the bit once per line."),
                    "cksw", cksw != 0);
    }

    /* zatemnění a synchronizace, jak je ukazuje stavový registr */
    raster_flag("HBLN", NULL, "hbln", snap.hbln != 0);
    raster_flag("VBLN", NULL, "vbln", snap.vbln != 0);
    raster_flag("HSYNC", NULL, "sts_hsync", snap.sts_hsync != 0);
    raster_flag("VSYNC", NULL, "sts_vsync", snap.sts_vsync != 0);

    /* Signál Tempo a jeho dělič:
     *  - tempo = současný stav bitu Tempo (jak ho vrací stavový registr);
     *  - tempo_divider = živý čítač 0..228;
     *  - ctc0_divider = konstanta překladu GDGCLK_CTC0_DIVIDER: kolik taktů
     *    GDGCLK tvoří jeden takt CTC0 (MZ-800 16, MZ-1500 16, MZ-700 NTSC 13,
     *    MZ-700 PAL 16). */
    raster_flag(_("Tempo"), NULL, "tempo", snap.tempo != 0);
    raster_number(_("Tempo divider"), NULL, "tempo_divider", snap.tempo_divider);
    raster_number(_("CTC0 divider"), NULL, "ctc0_divider", snap.ctc0_divider);

    ui_kv_table_end();
}

/* ---- Vstupní bod -------------------------------------------------------- */

void imgui_gdg_state_window(bool *p_open)
{
    /* Stabilní ID "GDGState" drží polohu okna nezávisle na překladu titulku. */
    const st_UI_WINDOW_SPEC win_spec = { _("GDG State###GDGState"), "GDGState", GDG_WINDOW_W, 0.0f, GDG_WINDOW_W, 0.0f,
                                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize, UI_WINDOW_PLACE_PORTRAIT,
                                         UI_WINDOW_KIND_FORM };
    if (ui_window_begin(&win_spec, p_open))
    {
        const bool do_close = ui_window_escape_pressed();

        /* tělo podle stroje; v daném buildu existuje jen jedna z funkcí */
#if MZARCH == 800
        gdg_window_render_mz800();
#elif MZARCH == 700
        gdg_window_render_mz700();
#elif MZARCH == 1500
        gdg_window_render_mz1500();
#endif

        if (do_close) *p_open = false;
    }
    ui_window_end();
}
