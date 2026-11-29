/**
 * @file pioz80_window.cpp
 * @brief Debugger: okno stavu obvodu Z80 PIO (Z80 PIO State).
 *
 * Živý pohled na vnitřní stav Z80 PIO, obnovovaný každý snímek:
 *  - horní pruh: INT a IEO (řetěz priorit přerušení), port, který drží
 *    přerušení, a odložené povolení přerušení (událost ICENA);
 *  - záložky Port A / Port B: seznam šesti registrů s bitovými buňkami
 *    (poslední řídicí bajt, výběr směru Mode 3, datový výstup, maskovaný
 *    vstup, vektor přerušení, maska přerušení) a tabulka stavu (mód,
 *    očekávaný další řídicí bajt, pole řídicího slova přerušení, stav
 *    přerušení portu, poslední výsledek podmínky).
 *
 * Poslední řídicí bajt (`g_pioz80_port_a/b_last_ctrl_byte`) se vykládá
 * podle stavu automatu řídicího portu před jeho zápisem
 * (`g_pioz80_port_a/b_last_ctrl_expect`) funkcí pioz80_ctrl_decode()
 * z jádra: řídicí port je sekvenční automat a samotný bajt k výkladu nestačí.
 *
 * Hodnota, která se od minulého snímku změnila, je UI_CHANGE_HOLD_S
 * jantarová. Řádky nesou lidské popisky; název pole struktury je v bublině.
 *
 * Bez vedlejších účinků: čte jen strukturu `g_pioz80` a zrcadla, bez zámku
 * (jen skaláry). NIKDY nevolá `pioz80_read_byte()` / `pioz80_write_byte()` /
 * `pioz80_interrupt_*()`.
 *
 * Z80 PIO mají jen MZ-800 a MZ-1500 (`HAVE_PIOZ80 == 1`). Na MZ-700 je celé
 * tělo souboru vyřazené při překladu a funkce okna neexistuje.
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
#include "ui-imgui/debugger/pioz80_window.h"

#include <stdio.h>
#include <string.h>

#if HAVE_PIOZ80

#include "hw-generic/pioz80/pioz80.h"

extern "C"
{
    void imgui_pioz80_state_window(bool *p_open);
}

/** @brief Logická šířka okna Z80 PIO State. */
#define PIOZ80_WINDOW_W 680.0f

/* ------------------------------------------------------------------
 * Texty výčtů - indexy odpovídají hodnotám en_PIOZ80_*. Anglické zdrojové
 * texty jsou označené N_(); překládají se při kreslení.
 * ------------------------------------------------------------------ */

/** @brief Texty en_PIOZ80_PORT_MODE (Output / Input / Bidirectional / Control). */
static const char *const g_pioz80_port_mode_names[] = {
    N_("Mode 0 - Output"),
    N_("Mode 1 - Input"),
    N_("Mode 2 - Bidirectional"),
    N_("Mode 3 - Control"),
};

/** @brief Texty en_PIOZ80_EXPECT (další očekávaný bajt na řídicím portu). */
static const char *const g_pioz80_expect_names[] = {
    N_("Command"),
    N_("IO Mask Control Word (Mode 3 follow-up)"),
    N_("Interrupt Mask Control Word (ICW follow-up)"),
};

/** @brief Texty en_PIOZ80_ICENA. */
static const char *const g_pioz80_icena_names[] = {
    N_("Disabled"),
    N_("Enabled"),
};

/** @brief Texty en_PIOZ80_ICFNC (OR = kterýkoli bit, AND = všechny bity). */
static const char *const g_pioz80_icfnc_names[] = {
    N_("OR (any unmasked bit)"),
    N_("AND (all unmasked bits)"),
};

/** @brief Texty en_PIOZ80_ICLVL (úroveň, se kterou se bity porovnávají). */
static const char *const g_pioz80_iclvl_names[] = {
    N_("LOW (active 0)"),
    N_("HIGH (active 1)"),
};

/** @brief Texty en_PIOZ80_PORT_INT (stav přerušení portu). */
static const char *const g_pioz80_port_int_names[] = {
    N_("None (idle)"),
    N_("Pending (waiting for service)"),
    N_("Received (being serviced)"),
    N_("Re-Pending (queued during service)"),
};

/** @brief Texty en_PIOZ80_ICFNC_RESULT (poslední vyhodnocení podmínky přerušení). */
static const char *const g_pioz80_icfnc_result_names[] = {
    N_("FALSE"),
    N_("TRUE"),
};

/** @brief Texty en_PIOZ80_PORT_ID (PORT_A / PORT_B; PORT_NONE se kreslí zvlášť). */
static const char *const g_pioz80_port_id_names[] = {
    N_("Port A"),
    N_("Port B"),
};

/** @brief Počet položek pole. */
#define PIOZ80_COUNTOF(a) ((unsigned)(sizeof(a) / sizeof((a)[0])))

/* ------------------------------------------------------------------
 * Paměť zvýraznění změn
 * ------------------------------------------------------------------ */

/** @brief Paměť zvýraznění změn jednoho portu. */
struct st_PIOZ80_PORT_CHG
{
    st_UI_CHANGE ctrl;         /**< poslední řídicí bajt */
    st_UI_CHANGE io_mask;      /**< výběr směru */
    st_UI_CHANGE data_output;  /**< datový výstup */
    st_UI_CHANGE masked_input; /**< maskovaný vstup */
    st_UI_CHANGE vector;       /**< vektor přerušení */
    st_UI_CHANGE icmask;       /**< maska přerušení */
    st_UI_CHANGE mode;         /**< mód */
    st_UI_CHANGE expect;       /**< očekávaný další řídicí bajt */
    st_UI_CHANGE icena;        /**< povolení přerušení */
    st_UI_CHANGE icfnc;        /**< funkce přerušení */
    st_UI_CHANGE iclvl;        /**< úroveň přerušení */
    st_UI_CHANGE port_int;     /**< stav přerušení portu */
    st_UI_CHANGE result;       /**< poslední výsledek podmínky */
};

/**
 * @brief Paměť zvýraznění změn okna.
 *
 * Nuluje se, když se okno minulý snímek nekreslilo (po otevření začíná bez historie).
 */
static struct
{
    st_UI_CHANGE intr;          /**< INT */
    st_UI_CHANGE ieo;           /**< IEO */
    st_UI_CHANGE int_port;      /**< port držící přerušení */
    st_UI_CHANGE icena_event;   /**< odložené povolení (naplánováno, nebo ne) */
    st_UI_CHANGE icena_port;    /**< port odloženého povolení */
    st_PIOZ80_PORT_CHG port[2]; /**< porty A a B */
} s_chg;

/** @brief Číslo snímku, ve kterém se okno naposledy kreslilo. */
static int s_last_frame = -100;

/* ------------------------------------------------------------------
 * Výklad a kreslení
 * ------------------------------------------------------------------ */

/**
 * @brief Převede výklad řídicího bajtu z pioz80_ctrl_decode() na přeložený text.
 *
 * Výklad se počítá ze stavu automatu řídicího portu PŘED zápisem bajtu
 * (zrcadlo `g_pioz80_port_a/b_last_ctrl_expect`), takže Mode Control Word
 * pro Mode 3 a Interrupt Control Word s následující maskou zůstávají
 * vyložené správně i poté, co se automat jejich zápisem posunul.
 *
 * @param byte          Hodnota zrcadla (`g_pioz80_port_a/b_last_ctrl_byte`).
 * @param expect_before Stav automatu před zápisem tohoto bajtu.
 * @param[out] buf      Výstupní text, vždy ukončený nulou.
 * @param      size     Velikost výstupu v bajtech (> 0).
 */
static void pioz80_decode_last_ctrl_byte(uint8_t byte, en_PIOZ80_EXPECT expect_before, char *buf, size_t size)
{
    st_PIOZ80_CTRL_DECODE d;
    pioz80_ctrl_decode(byte, expect_before, &d);

    switch (d.kind)
    {
        case PIOZ80_CTRL_KIND_INT_MASK:
            snprintf(buf, size, _("Interrupt Mask follow-up (0=on, 1=off): 0x%02X"), d.value);
            break;
        case PIOZ80_CTRL_KIND_IO_SELECT:
            snprintf(buf, size, _("IO Select follow-up (0=output, 1=input): 0x%02X"), d.value);
            break;
        case PIOZ80_CTRL_KIND_IVW:
            snprintf(buf, size, _("Interrupt Vector Word (IM2 vector = 0x%02X)"), d.vector);
            break;
        case PIOZ80_CTRL_KIND_MCW:
            /* jméno módu se překládá: věta kolem něj přeložená je */
            snprintf(buf, size, _("Mode Control Word -> %s"), _(g_pioz80_port_mode_names[d.mode & 0x03]));
            break;
        case PIOZ80_CTRL_KIND_ICW:
            snprintf(buf, size, _("Interrupt Control Word (ENA=%d FNC=%s LVL=%s MASK_follows=%d)"), (int)d.icena, d.icfnc ? "AND" : "OR",
                     d.iclvl ? "HIGH" : "LOW", (int)d.mask_follows);
            break;
        case PIOZ80_CTRL_KIND_IDW:
            snprintf(buf, size, _("Interrupt Disable Word (ENA=%d)"), (int)d.icena);
            break;
        case PIOZ80_CTRL_KIND_INVALID:
        default:
            snprintf(buf, size, _("Invalid control word (cmd=0x%X)"), (unsigned)d.cmd);
            break;
    }
}

/**
 * @brief Jméno portu podle en_PIOZ80_PORT_ID.
 * @param port_id Identifikátor portu.
 * @return Přeložené "Port A" / "Port B", pro jinou hodnotu "(none)".
 */
static const char *pioz80_port_name(en_PIOZ80_PORT_ID port_id)
{
    if (port_id == PIOZ80_PORT_A || port_id == PIOZ80_PORT_B) return _(g_pioz80_port_id_names[port_id]);
    return _("(none)");
}

/**
 * @brief Horní pruh okna: INT, IEO, port držící přerušení a odložené povolení přerušení.
 */
static void render_pioz80_strip(void)
{
    const unsigned intr = (unsigned)g_pioz80.interrupt;
    char buf[96];

    ui_strip_begin();
    ui_strip_flag("INT", (intr & PIOZ80_INTERRUPT_INT_BIT) != 0, &s_chg.intr);
    chip_tooltip(_("Active = PIO holds /INT on the bus"), "interrupt (bit 0)");
    ui_strip_flag("IEO", (intr & PIOZ80_INTERRUPT_IEO_BIT) != 0, &s_chg.ieo);
    chip_tooltip(_("Interrupt Enable Out (daisy chain to the next device)"), "interrupt (bit 1)");

    const bool has_port = g_pioz80.interrupt_port_id == PIOZ80_PORT_A || g_pioz80.interrupt_port_id == PIOZ80_PORT_B;
    ui_strip_text(_("Interrupting port"), pioz80_port_name(g_pioz80.interrupt_port_id), false, has_port ? UI_STATUS_REC : UI_STATUS_IDLE,
                  &s_chg.int_port, (uint64_t)(int64_t)g_pioz80.interrupt_port_id);
    chip_tooltip(_("Port holding the current INT (PORT_NONE = idle)"), "interrupt_port_id");

    /* hodnota -1 znamená, že žádná událost není naplánovaná (pioz80.h porovnává `(int)ticks != -1`) */
    const bool idle = (int)g_pioz80.icena_event.ticks == -1;
    if (idle) snprintf(buf, sizeof(buf), "%s", _("idle"));
    else snprintf(buf, sizeof(buf), "%s %u", _("scheduled"), g_pioz80.icena_event.ticks);
    ui_strip_text(_("Deferred enable"), buf, false, idle ? UI_STATUS_IDLE : UI_STATUS_OK, &s_chg.icena_event, idle ? 0u : 1u);
    chip_tooltip(_("Deferred ICENA event (idle = -1, otherwise GDG ticks)"), "icena_event.ticks");

    const bool has_ev_port = g_pioz80.icena_event_port_id == PIOZ80_PORT_A || g_pioz80.icena_event_port_id == PIOZ80_PORT_B;
    ui_strip_text(_("Deferred enable port"), pioz80_port_name(g_pioz80.icena_event_port_id), false, has_ev_port ? UI_STATUS_REC : UI_STATUS_IDLE,
                  &s_chg.icena_port, (uint64_t)(int64_t)g_pioz80.icena_event_port_id);
    chip_tooltip(_("Port for which icena_event is scheduled"), "icena_event_port_id");
    ui_strip_end();
}

/**
 * @brief Řádek tabulky stavu s textem výčtu; hodnota mimo rozsah se ukáže jako "???".
 * @param name     Přeložené jméno řádku.
 * @param tip      Přeložený text bubliny.
 * @param internal Název pole struktury (do bubliny).
 * @param value    Hodnota výčtu.
 * @param names    Texty výčtu označené N_().
 * @param count    Počet textů.
 * @param chg      Paměť změny.
 */
static void kv_enum(const char *name, const char *tip, const char *internal, unsigned value, const char *const *names, unsigned count,
                    st_UI_CHANGE *chg)
{
    ui_kv_row(name);
    chip_tooltip(tip, internal);
    if (value < count) ui_kv_text(_(names[value]), false, chg, value);
    else ui_kv_text("???", true, chg, value);
}

/**
 * @brief Tělo záložky jednoho portu: seznam registrů a tabulka stavu.
 *
 * @param port             Port (`&g_pioz80.port[i]`); nesmí být NULL.
 * @param last_ctrl_byte   Zrcadlo posledního řídicího bajtu portu.
 * @param last_ctrl_expect Stav automatu řídicího portu před zápisem toho bajtu.
 * @param ctrl_internal    Název zrcadla posledního řídicího bajtu (do bubliny).
 * @param chg              Paměť zvýraznění změn portu.
 * @post Stav čipu se nemění.
 */
static void render_pioz80_port(const st_PIOZ80_PORT *port, uint8_t last_ctrl_byte, en_PIOZ80_EXPECT last_ctrl_expect,
                               const char *ctrl_internal, st_PIOZ80_PORT_CHG *chg)
{
    char decoded[192];
    pioz80_decode_last_ctrl_byte(last_ctrl_byte, last_ctrl_expect, decoded, sizeof(decoded));

    if (ui_reg_list_begin("pioz80_regs"))
    {
        ui_reg_list_row(_("Control byte (last written)"), last_ctrl_byte, 8, decoded, &chg->ctrl);
        chip_tooltip(_("Mirror: last byte written to the control port (debug only)"), ctrl_internal);

        /* výběr směru platí jen v Mode 3; jinde je řádek zašedlý */
        const bool mode3 = port->mode == PIOZ80_PORT_MODE3_USER;
        if (!mode3) ImGui::BeginDisabled();
        ui_reg_list_row(_("I/O select (Mode 3)"), port->io_mask, 8, mode3 ? _("1 = input") : _("(Mode 3 only)"), &chg->io_mask);
        if (!mode3) ImGui::EndDisabled();
        chip_tooltip(mode3 ? _("Mode 3 IO Mask: bit 0 = output, bit 1 = input") : _("IO Mask is relevant only in Mode 3 (Control)"), "io_mask");

        ui_reg_list_row(_("Data output"), port->data_output, 8, NULL, &chg->data_output);
        chip_tooltip(_("Data Output Register - last byte written OUT (data port)"), "data_output");

        ui_reg_list_row(_("Data input (masked)"), port->masked_input, 8, NULL, &chg->masked_input);
        chip_tooltip(_("Masked input snapshot - what IN (data port) returns"), "masked_input");

        ui_reg_list_row(_("Interrupt vector"), port->interrupt_vector, 8, _("IM2 vector"), &chg->vector);
        chip_tooltip(_("IM2 vector (7-bit, bit 0 always 0)"), "interrupt_vector");

        ui_reg_list_row(_("Interrupt mask"), port->icmask, 8, _("0 = monitored"), &chg->icmask);
        chip_tooltip(_("Interrupt Control Mask: bit 0 = on, bit 1 = off"), "icmask");
        ui_reg_list_end();
    }

    if (ui_kv_table_begin("pioz80_state"))
    {
        kv_enum(_("Mode"), _("Active port mode (Mode Set decoded from Last CB)"), "mode", (unsigned)port->mode, g_pioz80_port_mode_names,
                PIOZ80_COUNTOF(g_pioz80_port_mode_names), &chg->mode);
        kv_enum(_("Next control byte"), _("Sequential state machine of the control port"), "ctrl_expect", (unsigned)port->ctrl_expect,
                g_pioz80_expect_names, PIOZ80_COUNTOF(g_pioz80_expect_names), &chg->expect);
        kv_enum(_("Interrupt enable"), _("Interrupt Enable (Enabled / Disabled)"), "icena", (unsigned)port->icena, g_pioz80_icena_names,
                PIOZ80_COUNTOF(g_pioz80_icena_names), &chg->icena);
        kv_enum(_("Interrupt function"), _("Interrupt Control Function (OR / AND)"), "icfnc", (unsigned)port->icfnc, g_pioz80_icfnc_names,
                PIOZ80_COUNTOF(g_pioz80_icfnc_names), &chg->icfnc);
        kv_enum(_("Interrupt level"), _("Interrupt Control Level (LOW / HIGH)"), "iclvl", (unsigned)port->iclvl, g_pioz80_iclvl_names,
                PIOZ80_COUNTOF(g_pioz80_iclvl_names), &chg->iclvl);
        kv_enum(_("Interrupt pipeline"), _("Current interrupt pipeline state of this port"), "port_int", (unsigned)port->port_int,
                g_pioz80_port_int_names, PIOZ80_COUNTOF(g_pioz80_port_int_names), &chg->port_int);
        kv_enum(_("Last condition result"), _("Last ICFNC evaluation (TRUE = INT condition met)"), "last_intfnc_result",
                (unsigned)port->last_intfnc_result, g_pioz80_icfnc_result_names, PIOZ80_COUNTOF(g_pioz80_icfnc_result_names), &chg->result);
        ui_kv_table_end();
    }
}

/**
 * @brief Okno Z80 PIO State: horní pruh přerušení a záložky Port A / Port B.
 *
 * Okno má pevnou šířku PIOZ80_WINDOW_W a výšku podle obsahu (obě záložky
 * jsou stejně vysoké). Funkce existuje jen v buildech s `HAVE_PIOZ80 == 1`
 * (MZ-800, MZ-1500).
 *
 * @param p_open Příznak otevření okna; křížek a Esc ho nastaví na false. Nesmí být NULL.
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
void imgui_pioz80_state_window(bool *p_open)
{
    const st_UI_WINDOW_SPEC win_spec = { _("Z80 PIO State###PIOZ80State"), "PIOZ80State", PIOZ80_WINDOW_W, 0.0f, PIOZ80_WINDOW_W, 0.0f,
                                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize, UI_WINDOW_PLACE_PORTRAIT,
                                         UI_WINDOW_KIND_FORM };
    if (ui_window_begin(&win_spec, p_open))
    {
        const bool do_close = ui_window_escape_pressed();
        if (ui_change_frame_gap(&s_last_frame)) memset(&s_chg, 0, sizeof(s_chg));

        render_pioz80_strip();

        if (ui_tabs_begin("pioz80_tabs"))
        {
            if (ui_tab(_L("Port A")))
            {
                ui_tabs_body_begin("a");
                render_pioz80_port(&g_pioz80.port[PIOZ80_PORT_A], g_pioz80_port_a_last_ctrl_byte,
                                   (en_PIOZ80_EXPECT)g_pioz80_port_a_last_ctrl_expect, "g_pioz80_port_a_last_ctrl_byte",
                                   &s_chg.port[0]);
                ui_tabs_body_end();
            }
            if (ui_tab(_L("Port B")))
            {
                ui_tabs_body_begin("b");
                render_pioz80_port(&g_pioz80.port[PIOZ80_PORT_B], g_pioz80_port_b_last_ctrl_byte,
                                   (en_PIOZ80_EXPECT)g_pioz80_port_b_last_ctrl_expect, "g_pioz80_port_b_last_ctrl_byte",
                                   &s_chg.port[1]);
                ui_tabs_body_end();
            }
            ui_tabs_end();
        }

        if (do_close) *p_open = false;
    }
    ui_window_end();
}

#endif /* HAVE_PIOZ80 */
