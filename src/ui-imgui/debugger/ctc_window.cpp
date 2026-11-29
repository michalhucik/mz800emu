/**
 * @file ctc_window.cpp
 * @brief Debugger: okno stavu čítače Intel 8253 (CTC 8253 State).
 *
 * Živý pohled na vnitřní stav tří čítačů, obnovovaný každý snímek:
 *  - pás "Control word": poslední bajt zapsaný do registru řídicího slova
 *    s bitovými buňkami, poli SC / RL / MODE / BCD a jejich dekódováním;
 *  - porovnávací tabulka CTC0 / CTC1 / CTC2: signály, konfigurace, stav
 *    automatu, čítač a předvolby, hodnoty Mode 3, naplánovaná událost
 *    (jen s MZ800EMU_CFG_CLK1M1_FAST) a přítomnost výstupního callbacku.
 *
 * Hodnota, která se od minulého snímku změnila, je UI_CHANGE_HOLD_S
 * jantarová. Řádky nesou lidské popisky; název pole struktury je v bublině.
 *
 * Bez vedlejších účinků:
 *  - čte jen pole `g_ctc8253[i]` (struktura je veřejná v ctc8253.h)
 *    a zrcadlo `g_ctc8253_last_cw_byte`, bez zámku (jen skaláry);
 *  - NIKDY nevolá `ctc8253_read_byte()` / `ctc8253_write_byte()` - obě
 *    cesty mění stav čipu (posun rl_byte, nulování záchytu, zpracování CW).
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
#include <cstdio>
#include <cstring>

#include "i18n.h"

#include "mzarch/mzarch_config.h"

#include "hw-generic/ctc8253/ctc8253.h"

#include "ui-imgui/debugger/chip_window_helpers.h"
#include "ui-imgui/debugger/ctc_window.h"

extern "C"
{
    void imgui_ctc_state_window(bool *p_open);
}

/** @brief Logická šířka okna CTC 8253 State (tři sloupce hodnot vedle sebe). */
#define CTC_WINDOW_W 720.0f
/** @brief Počet čítačů čipu. */
#define CTC_COUNTERS 3

/* ---------- Texty výčtů ---------- */

/**
 * Slovní popis CTC modů (Mode 0-5) dle Intel 8253 datasheet.
 * Indexováno hodnotou en_CTC_MODE (0..5).
 */
static const char *const k_ctc_mode_names[] = {
    N_("Mode 0 Interrupt on Terminal Count"),
    N_("Mode 1 Hardware retriggerable one-shot"),
    N_("Mode 2 Rate generator"),
    N_("Mode 3 Square wave"),
    N_("Mode 4 Software trigger strobe"),
    N_("Mode 5 Hardware trigger strobe"),
};

/**
 * Slovní popis en_CTC_RLF (Read/Load Format).
 * Hodnota 0 nepoužívána (8253 ji bere jako "Counter Latch" cmd, ale interně
 * v emu se rlf inicializuje na 1..3); zobrazujeme placeholder pro robustnost.
 */
static const char *const k_ctc_rlf_names[] = {
    N_("Latch"),     /* 0 - 8253 HW interpretuje jako latch counter cmd */
    N_("LSB only"),  /* 1 = CTC_RLF_LSB */
    N_("MSB only"),  /* 2 = CTC_RLF_MSB */
    N_("LSB + MSB"), /* 3 = CTC_RLF_LSBMSB */
};

/**
 * Slovní popis en_CTC_STATE (vnitřní stavový automat čítače).
 * Indexováno hodnotou enum (0..10).
 */
static const char *const k_ctc_state_names[] = {
    N_("INIT"),                /* bylo vlozeno CW */
    N_("INIT_DONE"),           /* po sestupne CLK */
    N_("LOAD"),                /* zahajen LOAD */
    N_("PRESET_ERROR"),        /* PRESET = 1 v MODE 2 */
    N_("LOAD_DONE"),           /* nasleduje PRESET */
    N_("WAIT_GATE1"),          /* cekame na GATE = 1 */
    N_("PRESET"),              /* priprava pred zacatkem odectu */
    N_("PRESET32"),            /* priprava, do VALUE vlozime 32 */
    N_("COUNTDOWN"),           /* odecet s cilem */
    N_("MODE1_TRIGGER_ERROR"), /* MODE1: trigger pred LOAD_DONE */
    N_("BLIND_COUNT"),         /* odecet bez cile */
};

/**
 * Popis SC (Select Counter) pole z Control Word.
 * 0..2 = CTC0..2, 3 = ilegalni (8253) / Read-Back (8254 - tady nepouzito).
 */
static const char *const k_ctc_sc_names[] = {
    N_("Counter 0"),
    N_("Counter 1"),
    N_("Counter 2"),
    N_("Illegal (Read-Back not supported)"),
};

/** @brief Počet položek pole. */
#define CTC_COUNTOF(a) ((unsigned)(sizeof(a) / sizeof((a)[0])))

/* ---------- Paměť zvýraznění změn ---------- */

/** @brief Řádky porovnávací tabulky, které mají paměť zvýraznění změny. */
enum en_CTC_ROW
{
    CTC_ROW_OUT = 0,
    CTC_ROW_GATE,
    CTC_ROW_MODE,
    CTC_ROW_BCD,
    CTC_ROW_RLF,
    CTC_ROW_STATE,
    CTC_ROW_LOAD_DONE,
    CTC_ROW_RL_BYTE,
    CTC_ROW_LATCH_OP,
    CTC_ROW_VALUE,
    CTC_ROW_PRESET_VALUE,
    CTC_ROW_PRESET_LATCH,
    CTC_ROW_READ_LATCH,
    CTC_ROW_MODE3_DEST,
    CTC_ROW_MODE3_HALF,
    CTC_ROW_LAST_EVENT,
    CTC_ROW_EVENT_TICKS,
    CTC_ROW_OUTPUT_CB,
    CTC_ROW_COUNT
};

/**
 * @brief Paměť zvýraznění změn okna.
 *
 * Nuluje se, když se okno minulý snímek nekreslilo (po otevření začíná bez historie).
 */
static struct
{
    st_UI_CHANGE cw;                                /**< řídicí slovo */
    st_UI_CHANGE cell[CTC_ROW_COUNT][CTC_COUNTERS]; /**< buňky tabulky */
} s_chg;

/** @brief Číslo snímku, ve kterém se okno naposledy kreslilo. */
static int s_last_frame = -100;

/* ---------- Kreslení ---------- */

/**
 * @brief Vykreslí pás posledního řídicího slova s dekódováním polí.
 *
 * Bez vedlejších účinků: čte jen zrcadlo `g_ctc8253_last_cw_byte`.
 */
static void render_control_word(void)
{
    const uint8_t cw = g_ctc8253_last_cw_byte;

    /* Pole řídicího slova Intel 8253:
     *   D7-D6 = SC  (Select Counter)
     *   D5-D4 = RL  (Read/Load Format)
     *   D3-D1 = M   (Mode 0-5; hodnoty 6 a 7 se mapují na Mode 2 a 3)
     *   D0    = BCD (0 = binary, 1 = BCD)
     */
    const unsigned sc = (cw >> 6) & 0x03u;
    const unsigned rlf = (cw >> 4) & 0x03u;
    const unsigned mode_raw = (cw >> 1) & 0x07u;
    const unsigned bcd = cw & 0x01u;

    /* pole módu má 3 bity, 8253 zná jen 0..5; 6 je Mode 2, 7 je Mode 3 */
    unsigned mode_resolved = mode_raw;
    if (mode_raw == 6) mode_resolved = 2;
    else if (mode_raw == 7) mode_resolved = 3;

    static const st_UI_BITFIELD fields[] = {{7, 6, "SC"}, {5, 4, "RL"}, {3, 1, "MODE"}, {0, 0, "BCD"}};

    ui_reg_band_begin(_("Control word"), _("last written"));
    ui_reg_band_value(cw, 8, &s_chg.cw);
    ui_reg_band_fields(fields, 4);
    ui_reg_band_decode("SC", _(k_ctc_sc_names[sc]), false);
    ui_reg_band_decode("RL", _(k_ctc_rlf_names[rlf]), false);
    {
        char buf[160];
        const char *mode_name = (mode_resolved < CTC_COUNTOF(k_ctc_mode_names)) ? _(k_ctc_mode_names[mode_resolved]) : "???";
        if (mode_raw != mode_resolved) snprintf(buf, sizeof(buf), "%s (%u -> %u)", mode_name, mode_raw, mode_resolved);
        else snprintf(buf, sizeof(buf), "%s", mode_name);
        ui_reg_band_decode("MODE", buf, false);
    }
    ui_reg_band_decode("BCD", bcd ? "1 (BCD)" : "0 (binary)", !bcd);
    ui_reg_band_end();
    {
        /* dnešní bubliny řádku CW byte a jeho čtyř polí v jedné */
        char tip[1024];
        snprintf(tip, sizeof(tip), "%s\n\nSC: %s\nRL: %s\nMODE: %s\nBCD: %s",
                 _("Last byte written to the CW register (IORQ 0xD7 / MMIO 0xE007). Mirror, not a HW read."),
                 _("Select Counter - which counter was configured by this CW"),
                 _("Read/Load Format - how counter registers will be accessed"),
                 _("Counter operating mode 0-5. Values 6/7 are aliases of Mode 2/3."),
                 _("0 = binary counting, 1 = BCD (4-decade)"));
        chip_tooltip(tip, "g_ctc8253_last_cw_byte");
    }
}

/**
 * @brief Buňka tabulky s textem výčtu; hodnota mimo rozsah se ukáže jako "???".
 * @param value Hodnota výčtu.
 * @param names Texty výčtu označené N_() (překládají se zde).
 * @param count Počet textů.
 * @param chg   Paměť změny buňky.
 */
static void cell_enum(unsigned value, const char *const *names, unsigned count, st_UI_CHANGE *chg)
{
    if (value < count) ui_cmp_cell_text(_(names[value]), false, chg, value);
    else ui_cmp_cell_text("???", true, chg, value);
}

/**
 * @brief Vykreslí porovnávací tabulku tří čítačů.
 *
 * Bez vedlejších účinků: čte jen pole `g_ctc8253[0..2]`.
 */
static void render_counters(void)
{
    const st_CTC8253 *const c = g_ctc8253;
    static const char *const columns[CTC_COUNTERS] = {"CTC0", "CTC1", "CTC2"};
    if (!ui_cmp_table_begin("ctc_counters", columns, CTC_COUNTERS)) return;

    /* signály */
    ui_cmp_row(_("OUT"));
    chip_tooltip(_("Current counter output (0 / 1) - feeds output_cb consumer (e.g. PSG, INT)"), "out");
    for (int i = 0; i < CTC_COUNTERS; i++) ui_cmp_cell_flag(c[i].out != 0, &s_chg.cell[CTC_ROW_OUT][i]);

    ui_cmp_row(_("GATE"));
    chip_tooltip(_("Last known level of the GATE input"), "gate");
    for (int i = 0; i < CTC_COUNTERS; i++) ui_cmp_cell_flag(c[i].gate != 0, &s_chg.cell[CTC_ROW_GATE][i]);

    /* konfigurace */
    ui_cmp_row(_("Mode"));
    chip_tooltip(_("Counter operating mode"), "mode");
    for (int i = 0; i < CTC_COUNTERS; i++) cell_enum((unsigned)c[i].mode, k_ctc_mode_names, CTC_COUNTOF(k_ctc_mode_names), &s_chg.cell[CTC_ROW_MODE][i]);

    ui_cmp_row(_("BCD"));
    chip_tooltip(_("0 = binary counting, 1 = BCD"), "bcd");
    for (int i = 0; i < CTC_COUNTERS; i++) ui_cmp_cell_flag(c[i].bcd != 0, &s_chg.cell[CTC_ROW_BCD][i]);

    ui_cmp_row(_("Read/Load format"));
    chip_tooltip(_("Read/Load Format - how many bytes and in what order are transferred via the data port"), "rlf");
    for (int i = 0; i < CTC_COUNTERS; i++) cell_enum((unsigned)c[i].rlf, k_ctc_rlf_names, CTC_COUNTOF(k_ctc_rlf_names), &s_chg.cell[CTC_ROW_RLF][i]);

    /* stavový automat */
    ui_cmp_row(_("State"));
    chip_tooltip(_("Internal state of the counter / sequencer"), "state");
    for (int i = 0; i < CTC_COUNTERS; i++)
        cell_enum((unsigned)c[i].state, k_ctc_state_names, CTC_COUNTOF(k_ctc_state_names), &s_chg.cell[CTC_ROW_STATE][i]);

    ui_cmp_row(_("Load done"));
    chip_tooltip(_("LOAD sequence finished (preset value valid)"), "load_done");
    for (int i = 0; i < CTC_COUNTERS; i++) ui_cmp_cell_flag(c[i].load_done != 0, &s_chg.cell[CTC_ROW_LOAD_DONE][i]);

    ui_cmp_row(_("R/L sequence byte"));
    chip_tooltip(_("Bytes already written / read in current R/L sequence (8253 has only one internal register)"), "rl_byte");
    for (int i = 0; i < CTC_COUNTERS; i++) {
        char buf[16];
        snprintf(buf, sizeof(buf), "%u", c[i].rl_byte);
        ui_cmp_cell_text(buf, false, &s_chg.cell[CTC_ROW_RL_BYTE][i], c[i].rl_byte);
    }

    ui_cmp_row(_("Latch pending"));
    chip_tooltip(_("1 = read_latch holds a latched snapshot for reading"), "latch_op");
    for (int i = 0; i < CTC_COUNTERS; i++) ui_cmp_cell_flag(c[i].latch_op != 0, &s_chg.cell[CTC_ROW_LATCH_OP][i]);

    /* hodnoty čítače */
    ui_cmp_divider();
    ui_cmp_row(_("Counter"));
    chip_tooltip(_("Current counter value (16-bit, live countdown)"), "value");
    for (int i = 0; i < CTC_COUNTERS; i++) ui_cmp_cell_hexdec((uint16_t)c[i].value, 4, &s_chg.cell[CTC_ROW_VALUE][i]);

    ui_cmp_row(_("Preset (active)"));
    chip_tooltip(_("Active preset / divisor (counter reaches 0)"), "preset_value");
    for (int i = 0; i < CTC_COUNTERS; i++) ui_cmp_cell_hexdec((uint16_t)c[i].preset_value, 4, &s_chg.cell[CTC_ROW_PRESET_VALUE][i]);

    ui_cmp_row(_("Preset (queued)"));
    chip_tooltip(_("Queued preset waiting to be applied (rolling load)"), "preset_latch");
    for (int i = 0; i < CTC_COUNTERS; i++) ui_cmp_cell_hexdec((uint16_t)c[i].preset_latch, 4, &s_chg.cell[CTC_ROW_PRESET_LATCH][i]);

    ui_cmp_row(_("Read latch"));
    chip_tooltip(_("Snapshot value for the pending read sequence"), "read_latch");
    for (int i = 0; i < CTC_COUNTERS; i++) ui_cmp_cell_hexdec((uint16_t)c[i].read_latch, 4, &s_chg.cell[CTC_ROW_READ_LATCH][i]);

    /* hodnoty Mode 3: řádky jsou vidět vždy, čítač v jiném módu má pomlčku */
    ui_cmp_row(_("Mode 3 target"));
    chip_tooltip(_("Mode 3: target value for the current half-period"), "mode3_destination_value");
    for (int i = 0; i < CTC_COUNTERS; i++) {
        if (c[i].mode == CTC_MODE3) ui_cmp_cell_hexdec((uint16_t)c[i].mode3_destination_value, 4, &s_chg.cell[CTC_ROW_MODE3_DEST][i]);
        else ui_cmp_cell_text("-", true, NULL, 0);
    }

    ui_cmp_row(_("Mode 3 half period"));
    chip_tooltip(_("Mode 3: half period (used to generate 50% duty square wave)"), "mode3_half_value");
    for (int i = 0; i < CTC_COUNTERS; i++) {
        if (c[i].mode == CTC_MODE3) ui_cmp_cell_hexdec((uint16_t)c[i].mode3_half_value, 4, &s_chg.cell[CTC_ROW_MODE3_HALF][i]);
        else ui_cmp_cell_text("-", true, NULL, 0);
    }

    ui_cmp_divider();
#ifdef MZ800EMU_CFG_CLK1M1_FAST
    /* Rychlá cesta CLK1M1: čítač si pamatuje čas poslední události a má
     * naplánovanou další. Pole ve struktuře jsou u všech čítačů. */
    ui_cmp_row(_("Last event (ticks)"));
    chip_tooltip(_("Total ticks at the time of the last CLK1M1 event (used for skip-ahead math)"), "clk1m1_last_event_total_ticks");
    for (int i = 0; i < CTC_COUNTERS; i++) {
        char buf[24];
        snprintf(buf, sizeof(buf), "%u", (unsigned)c[i].clk1m1_last_event_total_ticks);
        ui_cmp_cell_text(buf, false, &s_chg.cell[CTC_ROW_LAST_EVENT][i], (uint64_t)c[i].clk1m1_last_event_total_ticks);
    }

    /* st_EMUEVENT::ticks == -1 znamená "neaktivní" */
    ui_cmp_row(_("Scheduled event (ticks)"));
    chip_tooltip(_("Scheduled event ticks (-1 = inactive). Active only for CTC0 in MZ800 architecture."), "clk1m1_event.ticks");
    for (int i = 0; i < CTC_COUNTERS; i++) {
        const bool inactive = (int)c[i].clk1m1_event.ticks == -1;
        char buf[24];
        snprintf(buf, sizeof(buf), "%u", (unsigned)c[i].clk1m1_event.ticks);
        ui_cmp_cell_text(inactive ? _("(inactive)") : buf, inactive, &s_chg.cell[CTC_ROW_EVENT_TICKS][i], (uint64_t)c[i].clk1m1_event.ticks);
    }
#endif /* MZ800EMU_CFG_CLK1M1_FAST */

    /* přítomnost výstupního callbacku (někdo poslouchá změny OUT) */
    ui_cmp_row(_("Output callback"));
    chip_tooltip(_("Registered callback invoked on OUT change (typically audio sink / INT line)"), "output_cb");
    for (int i = 0; i < CTC_COUNTERS; i++) {
        const bool registered = c[i].output_cb != nullptr;
        ui_cmp_cell_text(registered ? _("registered") : _("(none)"), !registered, &s_chg.cell[CTC_ROW_OUTPUT_CB][i], registered ? 1u : 0u);
    }

    ui_cmp_table_end();
}

/**
 * @brief Okno CTC 8253 State: pás posledního řídicího slova a porovnávací tabulka tří čítačů.
 *
 * Okno má pevnou šířku CTC_WINDOW_W a výšku podle obsahu. Stabilní ID
 * "CTCState" drží polohu okna nezávisle na překladu titulku.
 *
 * @param p_open Příznak otevření okna; křížek a Esc ho nastaví na false. Nesmí být NULL.
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
void imgui_ctc_state_window(bool *p_open)
{
    const st_UI_WINDOW_SPEC win_spec = { _("CTC 8253 State###CTCState"), "CTCState", CTC_WINDOW_W, 0.0f, CTC_WINDOW_W, 0.0f,
                                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize, UI_WINDOW_PLACE_PORTRAIT,
                                         UI_WINDOW_KIND_FORM };
    if (ui_window_begin(&win_spec, p_open))
    {
        const bool do_close = ui_window_escape_pressed();
        if (ui_change_frame_gap(&s_last_frame)) memset(&s_chg, 0, sizeof(s_chg));

        render_control_word();
        render_counters();

        if (do_close) *p_open = false;
    }
    ui_window_end();
}
