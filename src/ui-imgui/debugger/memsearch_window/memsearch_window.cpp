/*
 * memsearch_window.cpp - okno Memory Search (postupné hledání proměnných).
 *
 * Dva panely a stavový řádek:
 *   - levý panel pevné šířky s formulářem o dvou oddílech: "Search in"
 *     (předvolba prostoru, typ, šířka, pořadí bajtů, zarovnání, kódování
 *     číslic, povolení velkého prostoru - ukládá se do [MEMSEARCH_WINDOW] -
 *     a tlačítko New Search) a "Filter" (operace, reference, hodnota,
 *     negace, nový vzorek, náhled a tlačítko Apply Filter),
 *   - pravý panel: lišta (Sample, Undo, Redo, vpravo počet kandidátů, krok
 *     a snímek vzorku) a tabulka kandidátů (ImGuiListClipper, jen pod
 *     MS_TABLE_MAX) s kontextovým menu: Memory Browser, Watch, write
 *     breakpoint, Freeze, Who wrote, kopie adresy, vyřazení,
 *   - stavový řádek se zprávou posledního kroku.
 *
 * Nastavení oddílu "Search in" platí pro příští New Search; běžící sezení
 * dál počítá s formátem, se kterým vzniklo (formulář na rozdíl upozorní).
 *
 * Sezení (st_MEMSEARCH_SESSION) vlastní okno a pracuje s ním jen UI
 * vlákno. Vzorek pořizuje emu vlákno přes dbg_ui_memsearch_sample
 * (DBGAPI_CMD_MEMSEARCH_SAMPLE), filtr a výpis běží tady. Převod kandidáta
 * na CPU adresu a zónu BP dělá memsearch_target() (stejně jako MCP
 * memsearch_list).
 *
 * Stabilní ID okna: "Memory Search###memsearch_window".
 *
 * ----------------------------- License -------------------------------------
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 * ---------------------------------------------------------------------------
 */

#include "ui-imgui/uikit/ui_scale.h"
#include "main.h"
#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <inttypes.h>

#include <glib.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "i18n.h"

#include "memsearch_window.h"
#include "ui-imgui/debugger/dbgapi_helpers.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"
#include "emulator/debugger/freeze/freeze.h"
#include "ui-imgui/debugger/membrowser/membrowser_window.h"
#include "ui-imgui/debugger/ramlog_window/ramlog_window.h"
#include "emulator/debugger/dbgapi_regions.h"
#include "emulator/debugger/dbgapi_ui.h"
#include "emulator/debugger/memsearch/memsearch.h"
#include "emulator/debugger/breakpoints.h"
#include "emulator/debugger/watch.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgelement.h"


/** Počet kandidátů, od kterého se tabulka nevypisuje (vypíše se jen méně). */
#define MS_TABLE_MAX 10000
/** Interval obnovy stavu MemExt pro sloupec Z80 (s). */
#define MS_MEMEXT_REFRESH_S 0.5
/** Timeout dotazu na stav MemExt (ms). */
#define MS_MEMEXT_TIMEOUT_MS 200
/** Výchozí šířka okna v logických px. */
#define MS_WIN_W 1000.0f
/** Výchozí výška okna v logických px. */
#define MS_WIN_H 620.0f
/** Nejmenší šířka okna v logických px. */
#define MS_WIN_MIN_W 640.0f
/** Nejmenší výška okna v logických px. */
#define MS_WIN_MIN_H 360.0f
/** Šířka levého panelu s formulářem v logických px. */
#define MS_LEFT_W 352.0f
/** Vnitřní okraj levého panelu v logických px. */
#define MS_LEFT_PAD 8.0f
/** Průhlednost podkladu řádku, který by náhled filtru odstranil (0 až 255). */
#define MS_PREVIEW_ALPHA 0x50


/** @brief Typy hodnot v pořadí kombo boxu (index = persistovaná hodnota `type`). */
static const char *const s_type_names[] = {
    "u8", "s8", "u16", "s16", "u24", "s24", "u32", "s32", "bcd", "digits",
};
#define MS_TYPE_COUNT ((int) (sizeof(s_type_names) / sizeof(s_type_names[0])))
#define MS_TYPE_BCD    8
#define MS_TYPE_DIGITS 9


/*
 * Persistované nastavení (vázané na INI, proto unsigned i u příznaků).
 *
 * @invariant s_p_space < MEMSEARCH_PRESET_COUNT, s_p_type < MS_TYPE_COUNT,
 *            s_p_digit_enc < MEMSEARCH_DIGITS_COUNT (hlídá INI rozsah).
 */
static unsigned s_p_space = MEMSEARCH_PRESET_RAM;
static unsigned s_p_type = 0;
static unsigned s_p_width = 2;
static unsigned s_p_big_endian = 0;
static unsigned s_p_aligned = 0;
static unsigned s_p_digit_enc = MEMSEARCH_DIGITS_DISPLAY;
static unsigned s_p_leading_space = 1;
static unsigned s_p_allow_large = 0;

/* Sezení okna (vlastní okno, jen UI vlákno). */
static st_MEMSEARCH_SESSION *s_sess = NULL;

/* Formulář filtru. */
static int s_op = MEMSEARCH_OP_EQ;
static int s_cmp = MEMSEARCH_CMP_VALUE;
static int64_t s_value = 0;
static int64_t s_value2 = 0;
static uint32_t s_mask = 0xFF;
static bool s_negate = false;
static bool s_take_sample = true;
static bool s_preview = false;

/* Text poslední chyby nebo zprávy (prázdný = žádná). */
static char s_msg[200] = "";
static bool s_msg_error = false;

/* Stav MemExt pro převod kandidátů na CPU adresu (obnova po MS_MEMEXT_REFRESH_S). */
static st_MEMSEARCH_MEMEXT s_mx;
static bool s_mx_valid = false;
static double s_mx_next = 0.0;

/* Vybraný kandidát (offset v prostoru). */
static bool s_sel_valid = false;
static uint32_t s_sel = 0;

/** Počet uložených voleb oddílu "Search in". */
#define MS_SETTINGS_COUNT 8
/* Volby oddílu "Search in", se kterými vzniklo běžící sezení (platí jen při s_sess != NULL). */
static unsigned s_sess_settings[MS_SETTINGS_COUNT];

/* Modál "Start a New Search?" (nové hledání nad běžícím sezením). */
static bool s_confirm_new = false;


/** @brief Zapamatuje zprávu pod ovládáním (chyba = červeně). */
static void ms_message(bool error, const char *text) {
    std::snprintf(s_msg, sizeof(s_msg), "%s", text ? text : "");
    s_msg_error = error;
}


/**
 * @brief Formát hodnoty podle persistovaného nastavení.
 * @param[out] f Formát.
 */
static void ms_fmt_from_settings(st_MEMSEARCH_FMT *f) {
    memset(f, 0, sizeof(*f));
    unsigned w = 1;
    (void) memsearch_type_from_name(s_type_names[s_p_type % MS_TYPE_COUNT], &f->type, &w);
    f->width = (w != 0) ? w : s_p_width;
    f->big_endian = s_p_big_endian != 0;
    f->aligned = s_p_aligned != 0;
    f->digit_enc = (en_MEMSEARCH_DIGIT_ENC) (s_p_digit_enc % MEMSEARCH_DIGITS_COUNT);
    f->leading_space = s_p_leading_space != 0;
}


/**
 * @brief Zkopíruje volby oddílu "Search in" do pole (pro srovnání s volbami běžícího sezení).
 * @param[out] out Pole MS_SETTINGS_COUNT hodnot.
 */
static void ms_settings_get(unsigned *out) {
    out[0] = s_p_space;
    out[1] = s_p_type;
    out[2] = s_p_width;
    out[3] = s_p_big_endian;
    out[4] = s_p_aligned;
    out[5] = s_p_digit_enc;
    out[6] = s_p_leading_space;
    out[7] = s_p_allow_large;
}


/**
 * @brief Liší se volby oddílu "Search in" od těch, se kterými vzniklo běžící sezení?
 * @return true = sezení běží a formulář ukazuje jiné volby (projeví se až dalším New Search).
 */
static bool ms_settings_differ(void) {
    if (!s_sess) return false;
    unsigned now[MS_SETTINGS_COUNT];
    ms_settings_get(now);
    return memcmp(now, s_sess_settings, sizeof(now)) != 0;
}


/** @brief Zavře sezení okna. */
static void ms_close(void) {
    memsearch_session_free(s_sess);
    s_sess = NULL;
    s_sel_valid = false;
}


/**
 * @brief Pořídí nový vzorek prostoru sezení přes emu vlákno.
 * @return Vzorek (uvolnit memsearch_sample_unref), NULL = timeout / chyba (zpráva nastavena).
 */
static st_MEMSEARCH_SAMPLE *ms_take_sample(void) {
    st_MEMSEARCH_SAMPLE *smp = memsearch_sample_new(memsearch_space_size(s_sess),
                                                    memsearch_span_count(s_sess));
    if (!smp) {
        ms_message(true, _("Not enough memory for the sample."));
        return NULL;
    }
    if (!dbg_ui_memsearch_sample(memsearch_span(s_sess, 0), memsearch_span_count(s_sess), smp)) {
        memsearch_sample_unref(smp);
        ms_message(true, _("The emulator did not respond in time."));
        return NULL;
    }
    return smp;
}


/** @brief New search: nové sezení nad zvoleným prostorem a první vzorek. */
static void ms_new_search(void) {
    ms_close();
    int count = 0;
    st_REGION_DESC *regs = dbgapi_regions_enumerate_dup(&count);
    st_MEMSEARCH_SPAN *spans = (st_MEMSEARCH_SPAN *) g_malloc0_n((gsize) (count > 0 ? count : 1),
                                                               sizeof(st_MEMSEARCH_SPAN));
    unsigned n = memsearch_spans_from_preset((en_MEMSEARCH_PRESET) s_p_space, regs, count, spans);
    g_free(regs);
    if (n == 0) {
        g_free(spans);
        ms_message(true, _("This memory space is not present in the current configuration."));
        return;
    }
    st_MEMSEARCH_FMT fmt;
    ms_fmt_from_settings(&fmt);
    const char *err = NULL;
    uint64_t total = 0;
    for (unsigned i = 0; i < n; i++) total += spans[i].length;
    s_sess = memsearch_session_new(spans, n, &fmt,
                                   s_p_allow_large ? MEMSEARCH_HARD_MAX_SPACE : MEMSEARCH_DEFAULT_MAX_SPACE,
                                   &err);
    g_free(spans);
    if (!s_sess) {
        char t[200];
        if (total > MEMSEARCH_DEFAULT_MAX_SPACE && !s_p_allow_large) {
            std::snprintf(t, sizeof(t), _("The space has %.1f MiB, more than 4 MiB. Enable \"Allow large space\" to search it."),
                          (double) total / (1024.0 * 1024.0));
        } else {
            /* Text z jádra je anglický (jádro je bez lokalizace). */
            std::snprintf(t, sizeof(t), "%s %s", _("Cannot start the search:"), err ? err : "");
        }
        ms_message(true, t);
        return;
    }
    ms_settings_get(s_sess_settings);
    st_MEMSEARCH_SAMPLE *smp = ms_take_sample();
    if (!smp) {
        ms_close();
        return;
    }
    if (!memsearch_start(s_sess, smp, NULL, &err)) {
        ms_message(true, err);
        ms_close();
    } else {
        ms_message(false, "");
    }
    memsearch_sample_unref(smp);
    s_mx_next = 0.0;
}


/** @brief Sample: nový vzorek bez filtrace. */
static void ms_sample(void) {
    st_MEMSEARCH_SAMPLE *smp = ms_take_sample();
    if (!smp) return;
    const char *err = NULL;
    if (!memsearch_sample(s_sess, smp, &err)) ms_message(true, err);
    else ms_message(false, "");
    memsearch_sample_unref(smp);
}


/**
 * @brief Filtr z formuláře.
 * @param[out] f Filtr.
 * @param[out] err Popis neplatného filtru.
 * @return true = filtr je pro sezení platný.
 */
static bool ms_filter_from_form(st_MEMSEARCH_FILTER *f, const char **err) {
    memset(f, 0, sizeof(*f));
    f->op = (en_MEMSEARCH_OP) s_op;
    f->compare_to = (en_MEMSEARCH_CMP) s_cmp;
    f->value = s_value;
    f->value2 = s_value2;
    f->mask = s_mask;
    f->negate = s_negate;
    return memsearch_filter_validate(f, memsearch_fmt(s_sess), err);
}


/** @brief Filter: zúží kandidáty (volitelně nejdřív nový vzorek). */
static void ms_filter(void) {
    st_MEMSEARCH_FILTER f;
    const char *err = NULL;
    if (!ms_filter_from_form(&f, &err)) {
        ms_message(true, err);
        return;
    }
    st_MEMSEARCH_SAMPLE *smp = NULL;
    if (s_take_sample) {
        smp = ms_take_sample();
        if (!smp) return;
    }
    uint64_t removed = 0;
    if (!memsearch_filter(s_sess, smp, &f, &removed, &err)) {
        ms_message(true, err);
    } else {
        char t[96];
        std::snprintf(t, sizeof(t), _("Removed %llu candidates."), (unsigned long long) removed);
        ms_message(false, t);
    }
    memsearch_sample_unref(smp);
}


/** @brief Obnoví stav MemExt (mapování oken), když prostor obsahuje MemExt. */
static void ms_refresh_memext(void) {
    double now = ImGui::GetTime();
    if (now < s_mx_next) return;
    s_mx_next = now + MS_MEMEXT_REFRESH_S;
    bool has = false;
    for (unsigned i = 0; s_sess && i < memsearch_span_count(s_sess); i++) {
        if (memsearch_span(s_sess, i)->region_kind == REGION_KIND_MEMEXT_RAM) has = true;
    }
    if (!has) {
        s_mx_valid = false;
        return;
    }
    st_DBGAPI_MEMEXT_INFO_PARAM mi;
    memset(&mi, 0, sizeof(mi));
    if (!dbgapi_ui_submit_cmd_sync(&g_dbgapi_cmdrq_queue, DBGAPI_CMD_GET_MEMEXT_INFO, &mi, NULL,
                                   MS_MEMEXT_TIMEOUT_MS)) {
        return;
    }
    memset(&s_mx, 0, sizeof(s_mx));
    s_mx.connected = mi.connected != 0;
    s_mx.pehu = strcmp(mi.type, "pehu") == 0;
    s_mx.map_valid = mi.map_available != 0;
    memcpy(s_mx.map, mi.current_map, sizeof(s_mx.map));
    s_mx_valid = true;
}


/**
 * @brief Krátký zobrazovaný název regionu kandidáta.
 * @param buf Výstup.
 * @param n Velikost výstupu.
 * @param kind en_REGION_KIND.
 * @param sub sub_id.
 */
static void ms_region_label(char *buf, size_t n, int kind, int sub) {
    switch ((en_REGION_KIND) kind) {
        case REGION_KIND_RAM:             std::snprintf(buf, n, "%s", _("User RAM")); break;
        case REGION_KIND_LOGICAL:         std::snprintf(buf, n, "%s", _("Logical Z80")); break;
        case REGION_KIND_VRAM_700_CHAR:   std::snprintf(buf, n, "%s", _("VRAM 700 char")); break;
        case REGION_KIND_VRAM_700_ATTR:   std::snprintf(buf, n, "%s", _("VRAM 700 attr")); break;
        case REGION_KIND_VRAM_PHYS_PLANE: std::snprintf(buf, n, _("VRAM plane %d"), sub + 1); break;
        case REGION_KIND_CGRAM_700:       std::snprintf(buf, n, "%s", _("CG-RAM")); break;
        case REGION_KIND_PCG_1500:        std::snprintf(buf, n, _("PCG %d"), sub + 1); break;
        case REGION_KIND_MEMEXT_RAM:      std::snprintf(buf, n, _("MemExt %02X"), (unsigned) sub); break;
        case REGION_KIND_RAMDISK_STD:     std::snprintf(buf, n, _("RAM disk %02X"), (unsigned) sub); break;
        case REGION_KIND_RAMDISK_PEZIK:   std::snprintf(buf, n, _("PEZIK %d/%d"), sub / 8, sub % 8); break;
        default:                          std::snprintf(buf, n, "%d/%d", kind, sub); break;
    }
}


/**
 * @brief Text buňky tabulky kandidátů bez vlastního chování (kliky patří položce přes celý řádek).
 *
 * Text je svisle vystředěný na výšku řádku (uvnitř tabulky nástroje má
 * rámeček prvku výšku řádku).
 *
 * @param text Text.
 * @param col Token barvy.
 * @param mono true = neproporcionálně.
 * @param right true = zarovnat k pravé hraně buňky.
 */
static void ms_cell(const char *text, ImU32 col, bool mono, bool right) {
    ImFont *font = mono ? ui_font_mono() : NULL;
    if (font) ImGui::PushFont(font, 0.0f);
    if (right) {
        const float w = ImGui::CalcTextSize(text).x;
        const float avail = ImGui::GetContentRegionAvail().x;
        if (avail > w) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + avail - w);
    }
    ImGui::AlignTextToFramePadding();
    ImGui::PushStyleColor(ImGuiCol_Text, col);
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
    if (font) ImGui::PopFont();
}


/**
 * @brief Hodnota do buňky tabulky (neplatná = pomlčka), zarovnaná vpravo.
 * @param v Hodnota.
 * @param col Token barvy platné hodnoty.
 */
static void ms_value_cell(const st_MEMSEARCH_VALUE *v, ImU32 col) {
    if (v->valid) {
        char t[32];
        std::snprintf(t, sizeof(t), "%" PRId64, v->value);
        ms_cell(t, col, true, true);
    } else {
        ms_cell("-", UI_COL_TEXT_DISABLED, true, true);
    }
}


/** @brief Typ Watch podle formátu hodnoty (BCD, číslice a 24 bitů jako bajty). */
static en_WATCH_TYPE ms_watch_type(const st_MEMSEARCH_FMT *f) {
    bool be = f->big_endian;
    if (f->type == MEMSEARCH_TYPE_UINT || f->type == MEMSEARCH_TYPE_SINT) {
        bool s = (f->type == MEMSEARCH_TYPE_SINT);
        switch (f->width) {
            case 1: return s ? WATCH_TYPE_I8 : WATCH_TYPE_U8;
            case 2: return s ? (be ? WATCH_TYPE_I16BE : WATCH_TYPE_I16LE) : (be ? WATCH_TYPE_U16BE : WATCH_TYPE_U16LE);
            case 4: return s ? (be ? WATCH_TYPE_I32BE : WATCH_TYPE_I32LE) : (be ? WATCH_TYPE_U32BE : WATCH_TYPE_U32LE);
            default: break;
        }
    }
    return WATCH_TYPE_BYTES;
}


/** @brief Zóna BP podle zóny memsearch. */
static en_BP_ZONE ms_bp_zone(en_MEMSEARCH_BPZONE z) {
    switch (z) {
        case MEMSEARCH_BPZONE_RAM:        return BP_ZONE_RAM;
        case MEMSEARCH_BPZONE_VRAM_FB:    return BP_ZONE_VRAM_FB;
        case MEMSEARCH_BPZONE_MMEXT_BANK: return BP_ZONE_MMEXT_BANK;
        default:                          return BP_ZONE_CPU_VIEW;
    }
}


/**
 * @brief Write breakpoint (MEM_W) na kandidáta přes CMD_BP_CREATE_WITH_INIT.
 * @param t Převod kandidáta (bp_zone != NONE).
 * @param width Šířka hodnoty.
 */
static void ms_add_write_bp(const st_MEMSEARCH_TARGET *t, unsigned width) {
    st_DBGAPI_BP_UPDATE_PARAM p;
    memset(&p, 0, sizeof(p));
    p.id = -1;
    p.update_mask = DBGAPI_BP_UM_ADDR | DBGAPI_BP_UM_TYPE | DBGAPI_BP_UM_ZONE;
    p.addr = t->bp_addr;
    p.type = (uint8_t) BPT_TYPE_MEM_W;
    p.zone = (uint8_t) ms_bp_zone(t->bp_zone);
    if (t->bp_zone == MEMSEARCH_BPZONE_MMEXT_BANK) {
        p.update_mask |= DBGAPI_BP_UM_BANK_ID | DBGAPI_BP_UM_ADDR_SPACE;
        p.bank_id = (uint8_t) t->bp_bank;
        p.bp_addr_space = (uint8_t) BP_ADDR_SPACE_BANK_OFFSET;
    }
    if (width > 1) {
        p.update_mask |= DBGAPI_BP_UM_ADDR_END | DBGAPI_BP_UM_ADDR_MATCH_MODE;
        p.addr_end = t->bp_addr_end;
        p.addr_match_mode = (uint8_t) BP_MATCH_RANGE;
    }
    int id = -1;
    if (dbg_ui_bp_create_with_init(&p, &id)) {
        char m[96];
        std::snprintf(m, sizeof(m), _("Write breakpoint %d created."), id);
        ms_message(false, m);
    } else {
        ms_message(true, _("The breakpoint could not be created."));
    }
}


/** @brief Kontextové menu kandidáta. */
static void ms_row_menu(const st_MEMSEARCH_ITEM *it) {
    const st_MEMSEARCH_FMT *f = memsearch_fmt(s_sess);
    st_MEMSEARCH_TARGET t;
    (void) memsearch_target(it->region_kind, it->sub_id, it->region_offset, f->width,
                            s_mx_valid ? &s_mx : NULL, &t);

    if (ImGui::MenuItem(_("Show in Memory Browser"))) {
        membrowser_window_show_at(it->region_kind, it->sub_id, it->region_offset);
    }
    if (ImGui::MenuItem(_("Add to Watch"), NULL, false, t.has_z80)) {
        char name[24];
        std::snprintf(name, sizeof(name), "ms_%04X", (unsigned) t.z80_addr);
        int idx = watch_add(name, t.z80_addr, -1);
        if (idx >= 0) {
            en_WATCH_TYPE wt = ms_watch_type(f);
            watch_set_type(idx, wt);
            if (watch_type_has_length(wt)) watch_set_length(idx, (uint16_t) f->width);
            if (g_gui) g_gui->showWatchWindow = true;
            ms_message(false, _("Added to Watch."));
        } else {
            ms_message(true, _("The watch could not be added."));
        }
    }
    if (!t.has_z80 && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ui_tooltip_show(_("Watch needs a CPU address; this cell is not mapped to the CPU now."));
    }
    if (ImGui::MenuItem(_("Add write breakpoint"), NULL, false, t.bp_zone != MEMSEARCH_BPZONE_NONE)) {
        ms_add_write_bp(&t, f->width);
    }
    if (t.bp_zone == MEMSEARCH_BPZONE_NONE && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ui_tooltip_show(_("A write breakpoint cannot match this cell (VRAM plane, CG-RAM, PCG, RAM disk or an unmapped MemExt bank)."));
    }
    /* CG-ROM Freeze nepodporuje (freeze_region_supported()). */
    const bool frz_sup = freeze_region_supported(it->region_kind);
    if (ImGui::MenuItem(_("Freeze at current value"), NULL, false, it->connected && frz_sup)) {
        /* Buď se zmrazí všechny bajty hodnoty, nebo žádný z nově přidaných: bajty přidané před selháním
         * se zase uvolní (bajt zmrazený už před touto akcí zůstává zmrazený). */
        bool ok = true;
        bool added[MEMSEARCH_MAX_WIDTH] = { false };
        for (unsigned b = 0; b < f->width && b < MEMSEARCH_MAX_WIDTH && ok; b++) {
            const bool was = freeze_is_frozen(it->region_kind, it->sub_id, it->region_offset + b, NULL);
            ok = dbg_ui_freeze_add(it->region_kind, it->sub_id, it->region_offset + b, it->cur.raw[b]);
            added[b] = ok && !was;
        }
        if (!ok) {
            for (unsigned b = 0; b < f->width && b < MEMSEARCH_MAX_WIDTH; b++) {
                if (added[b]) (void) dbg_ui_freeze_remove(it->region_kind, it->sub_id, it->region_offset + b);
            }
            ms_message(true, _("Freeze failed (the table holds at most 256 bytes)."));
        }
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ui_tooltip_show(frz_sup ? _("The value is written back once per frame: the program sees its own change until the end of the frame.")
                                : _("Freeze does not support the CG-ROM."));
    }
    if (ramlog_window_region_supported(it->region_kind) && ImGui::MenuItem(_("Who wrote this byte?"))) {
        ramlog_window_query_region(it->region_kind, it->sub_id, it->region_offset);
    }
    if (ImGui::MenuItem(_("Copy address"))) {
        char a[48];
        if (t.has_z80) std::snprintf(a, sizeof(a), "%04X", (unsigned) t.z80_addr);
        else std::snprintf(a, sizeof(a), "%05X", (unsigned) it->region_offset);
        ImGui::SetClipboardText(a);
    }
    ImGui::Separator();
    if (ImGui::MenuItem(_("Eliminate"))) {
        uint32_t o = it->offset;
        (void) memsearch_eliminate(s_sess, &o, 1);
        ms_message(false, _("Candidate eliminated."));
    }
}


/** @brief Tabulka kandidátů, nebo prázdný stav (žádné hledání, žádný kandidát, příliš mnoho kandidátů). */
static void ms_table(void) {
    if (!s_sess || !memsearch_started(s_sess)) {
        ui_empty_state(ICON_LC_SEARCH, _("No search"), _("Choose the space and press New Search."), NULL);
        return;
    }
    uint64_t total = memsearch_candidate_count(s_sess);
    if (total == 0) {
        ui_empty_state(ICON_LC_SEARCH, _("No candidates left."), _("Undo the last step or start a new search."), NULL);
        return;
    }
    if (total >= MS_TABLE_MAX) {
        char title[64], hint[200];
        std::snprintf(title, sizeof(title), _("%llu candidates"), (unsigned long long) total);
        std::snprintf(hint, sizeof(hint), _("The list is shown below %d. Change the value in the program and filter again."), MS_TABLE_MAX);
        ui_empty_state(ICON_LC_SEARCH, title, hint, NULL);
        return;
    }
    ms_refresh_memext();
    st_MEMSEARCH_FILTER pf;
    const char *perr = NULL;
    bool preview = s_preview && ms_filter_from_form(&pf, &perr);

    if (!ui_tool_table_begin("##ms_table", 7, ImGuiTableFlags_None)) return;
    /* Šířky sloupců z textu: hodnoty zarovnané vpravo a záhlaví kreslené zvlášť šířku sloupce samy neurčí.
     * Každý sloupec je široký jako jeho nejširší obsah nebo záhlaví. */
    unsigned width = memsearch_fmt(s_sess)->width;
    float region_w, off_w, z80_w, bytes_w, value_w;
    {
        UiMonoFontScope mono;
        off_w = ceilf(ImGui::CalcTextSize("DDDDD").x);
        z80_w = ceilf(ImGui::CalcTextSize("0xDDDD").x);
        bytes_w = ceilf(ImGui::CalcTextSize("DD").x) * (float) width;
        /* nejdelší desítkový zápis hodnoty dané šířky: celá čísla se znaménkem, BCD a číslice dvě místa na bajt */
        static const char *const k_int_samples[4] = { "-128", "-32768", "-8388608", "-2147483648" };
        const en_MEMSEARCH_TYPE vt = memsearch_fmt(s_sess)->type;
        if ((vt == MEMSEARCH_TYPE_UINT || vt == MEMSEARCH_TYPE_SINT) && width >= 1 && width <= 4) {
            value_w = ceilf(ImGui::CalcTextSize(k_int_samples[width - 1]).x);
        } else {
            value_w = ceilf(ImGui::CalcTextSize("00").x) * (float) width;
        }
    }
    region_w = ceilf(ImMax(ImGui::CalcTextSize(_("VRAM 700 char")).x, ImGui::CalcTextSize(_("Logical Z80")).x));
    bytes_w = ImMax(bytes_w, ceilf(ImGui::CalcTextSize(_("disconnected")).x));
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    const char *const heads[7] = { _("Region"), _("Offset (hex)"), _("Z80"), _("Bytes (hex)"), _("Current"), _("Previous"), _("First") };
    float head_w[7];
    for (int i = 0; i < 7; i++) {
        char upper[96];
        ui_text_upper(upper, sizeof(upper), heads[i]);
        head_w[i] = ceilf(ImGui::CalcTextSize(upper).x);
    }
    ImGui::PopFont();
    ImGui::TableSetupColumn(_L("Region##ms_col_region"), ImGuiTableColumnFlags_WidthFixed, ImMax(region_w, head_w[0]));
    ImGui::TableSetupColumn(_L("Offset (hex)##ms_col_offset"), ImGuiTableColumnFlags_WidthFixed, ImMax(off_w, head_w[1]));
    ImGui::TableSetupColumn(_L("Z80##ms_col_z80"), ImGuiTableColumnFlags_WidthFixed, ImMax(z80_w, head_w[2]));
    ImGui::TableSetupColumn(_L("Bytes (hex)##ms_col_bytes"), ImGuiTableColumnFlags_WidthFixed, ImMax(bytes_w, head_w[3]));
    ImGui::TableSetupColumn(_L("Current##ms_col_cur"), ImGuiTableColumnFlags_WidthFixed, ImMax(value_w, head_w[4]));
    ImGui::TableSetupColumn(_L("Previous##ms_col_prev"), ImGuiTableColumnFlags_WidthFixed, ImMax(value_w, head_w[5]));
    ImGui::TableSetupColumn(_L("First##ms_col_first"), ImGuiTableColumnFlags_WidthFixed, ImMax(value_w, head_w[6]));
    ui_tool_table_headers();

    const float row_h = ui_px(UI_TOOL_ROW_H);
    ImGuiListClipper clip;
    clip.Begin((int) total, row_h);
    while (clip.Step()) {
        for (int row = clip.DisplayStart; row < clip.DisplayEnd; row++) {
            uint32_t off = 0;
            st_MEMSEARCH_ITEM it;
            if (!memsearch_nth_candidate(s_sess, (uint64_t) row, &off)
                || !memsearch_item(s_sess, off, &it)) {
                break;
            }
            st_MEMSEARCH_TARGET t;
            (void) memsearch_target(it.region_kind, it.sub_id, it.region_offset, width,
                                    s_mx_valid ? &s_mx : NULL, &t);
            bool sel = s_sel_valid && s_sel == off;
            ui_tool_table_row(sel);
            if (preview && memsearch_eval(s_sess, off, &pf) == 0) {
                /* řádek, který by filtr odstranil */
                ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, (UI_COL_RED & ~IM_COL32_A_MASK) | ((ImU32) MS_PREVIEW_ALPHA << IM_COL32_A_SHIFT));
            }
            ImGui::PushID(row);
            /* položka přes celý řádek nese výběr a kontextové menu; texty buněk se kreslí přes ni */
            const ImVec2 pos = ImGui::GetCursorScreenPos();
            ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
            if (ImGui::Selectable("##row", sel, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap,
                                  ImVec2(0.0f, row_h))) {
                s_sel_valid = true;
                s_sel = off;
            }
            ImGui::PopStyleColor();
            if (ImGui::BeginPopupContextItem("##ms_row_ctx")) {
                s_sel_valid = true;
                s_sel = off;
                ms_row_menu(&it);
                ImGui::EndPopup();
            }
            if (!it.connected) ui_tooltip(_("The region was disconnected at the last sample; its candidates are kept unchanged."));
            ImGui::SetCursorScreenPos(pos);
            char reg[40];
            ms_region_label(reg, sizeof(reg), it.region_kind, it.sub_id);
            ms_cell(reg, UI_COL_TEXT, false, false);
            ImGui::TableSetColumnIndex(1);
            char num[16];
            std::snprintf(num, sizeof(num), "%05X", (unsigned) it.region_offset);
            ms_cell(num, UI_COL_TEXT_SECONDARY, true, false);
            ImGui::TableSetColumnIndex(2);
            if (t.has_z80) {
                std::snprintf(num, sizeof(num), "%04X", (unsigned) t.z80_addr);
                ms_cell("0x", UI_COL_TEXT_SECONDARY, true, false);
                ImGui::SameLine(0.0f, 0.0f);
                ms_cell(num, UI_COL_TEXT, true, false);
            } else {
                ms_cell("-", UI_COL_TEXT_DISABLED, true, false);
            }
            ImGui::TableSetColumnIndex(3);
            char hex[2 * MEMSEARCH_MAX_WIDTH + 1];
            for (unsigned b = 0; b < width; b++) std::snprintf(&hex[2 * b], 3, "%02X", it.cur.raw[b]);
            hex[2 * width] = '\0';
            if (it.connected) ms_cell(hex, UI_COL_TEXT_SECONDARY, true, false);
            else ms_cell(_("disconnected"), UI_COL_TEXT_DISABLED, false, false);
            ImGui::TableSetColumnIndex(4);
            ms_value_cell(&it.cur, UI_COL_TEXT);
            ImGui::TableSetColumnIndex(5);
            ms_value_cell(&it.prev, UI_COL_TEXT_SECONDARY);
            ImGui::TableSetColumnIndex(6);
            ms_value_cell(&it.first, UI_COL_TEXT_SECONDARY);
            ImGui::PopID();
        }
    }
    ui_tool_table_end();
}


/** @brief Tlačítko New Search: nad běžícím sezením se nejdřív zeptá (zahodí kandidáty i historii kroků). */
static void ms_request_new_search(void) {
    if (s_sess && memsearch_started(s_sess)) s_confirm_new = true;
    else ms_new_search();
}


/**
 * @brief Oddíl "Search in" formuláře: prostor, typ hodnoty a tlačítko New Search.
 *
 * Volby platí pro příští New Search; liší-li se od voleb běžícího sezení,
 * formulář to napíše pod volbami.
 */
static void ms_form_search_in(void) {
    ui_form_section(_("Search in"));
    const char *spaces[MEMSEARCH_PRESET_COUNT] = {
        _("User RAM"), _("Logical Z80"), _("VRAM"), _("MemExt banks"), _("RAM disks"), _("All writable"),
    };
    int sp = (int) (s_p_space % MEMSEARCH_PRESET_COUNT);
    ui_form_row(_("Space"));
    if (ui_combo("##ms_space", &sp, spaces, MEMSEARCH_PRESET_COUNT)) s_p_space = (unsigned) sp;
    ui_tooltip(_("User RAM: 64 KB as the CPU reads RAM (with a MemExt the banks mapped at sample time - "
                 "search the MemExt banks if the program switches them). Logical Z80: what the CPU "
                 "sees now, including ROM, VRAM and the 0xE000 ports (values from the last update)."));

    int ty = (int) (s_p_type % MS_TYPE_COUNT);
    ui_form_row(_("Type"));
    if (ui_combo("##ms_type", &ty, s_type_names, MS_TYPE_COUNT)) {
        s_p_type = (unsigned) ty;
        if (ty == MS_TYPE_DIGITS) {
            s_p_big_endian = 1;
            if (s_p_width < 1 || s_p_width > 8) s_p_width = 4;
        } else if (ty == MS_TYPE_BCD) {
            if (s_p_width < 1 || s_p_width > 4) s_p_width = 2;
        }
    }
    if (ty == MS_TYPE_BCD || ty == MS_TYPE_DIGITS) {
        int w = (int) s_p_width;
        const int maxw = (ty == MS_TYPE_BCD) ? 4 : 8;
        ui_form_row(_("Bytes"));
        if (ui_stepper_int("##ms_bytes", &w, 1, maxw, 1, NULL)) {
            if (w < 1) w = 1;
            if (w > maxw) w = maxw;
            s_p_width = (unsigned) w;
        }
    }

    const char *endian[2] = { _("LE (Z80)"), _("BE") };
    int be = s_p_big_endian ? 1 : 0;
    ui_form_row(_("Byte order"));
    if (ui_segmented("##ms_endian", endian, 2, &be)) s_p_big_endian = (unsigned) be;
    ui_tooltip(_("Digits: BE = the highest digit first (print order)."));

    bool al = s_p_aligned != 0;
    ui_form_row_nolabel();
    if (ui_checkbox(_L("Aligned"), &al)) s_p_aligned = al ? 1 : 0;
    ui_tooltip(_("Only positions whose offset is a multiple of the value width."));

    if (ty == MS_TYPE_DIGITS) {
        const char *enc[MEMSEARCH_DIGITS_COUNT] = { _("Raw 0x00-0x09"), _("ASCII 0x30-0x39"), _("Display code 0x20-0x29") };
        int e = (int) (s_p_digit_enc % MEMSEARCH_DIGITS_COUNT);
        ui_form_row(_("Digits"));
        if (ui_combo("##ms_digits", &e, enc, MEMSEARCH_DIGITS_COUNT)) s_p_digit_enc = (unsigned) e;
        bool ls = s_p_leading_space != 0;
        /* přes celou šířku formuláře: dlouhý popisek (němčina) by se ve sloupci prvků nevešel */
        ui_form_row_wide();
        if (ui_checkbox(_L("Leading spaces as zeros"), &ls)) s_p_leading_space = ls ? 1 : 0;
        ui_tooltip(_("Space is 0x20 in ASCII and 0x00 in the display code."));
    }

    bool lg = s_p_allow_large != 0;
    ui_form_row_nolabel();
    if (ui_checkbox(_L("Allow large space"), &lg)) s_p_allow_large = lg ? 1 : 0;
    ui_tooltip(_("Allow a space over 4 MiB (up to 32 MiB, e.g. a 16 MB RAM disk). The search keeps "
                 "three samples plus the undo history in memory."));

    if (ms_settings_differ()) {
        ui_form_hint_wide(_("The running search uses the settings it was started with. Start a new search to apply these."));
    }

    ui_form_row_wide();
    if (ui_button_icon(_L("New Search##ms_new"), ICON_LC_SEARCH, UI_BUTTON_PRIMARY, floorf(ImGui::GetContentRegionAvail().x))) ms_request_new_search();
    ui_test_mark("ms.new");
    ui_tooltip(_("Take a sample of the space; every position is a candidate. While the emulation "
                 "runs, the sample is taken at the next frame."));
}


/** @brief Oddíl "Filter" formuláře: operace, reference, hodnota, volby a tlačítko Apply Filter. */
static void ms_form_filter(void) {
    const char *ops[MEMSEARCH_OP_COUNT] = {
        _("equal to"), _("not equal to"), _("less than"), _("less or equal"), _("greater than"),
        _("greater or equal"), _("between"), _("increased"), _("decreased"), _("increased by"),
        _("decreased by"), _("changed"), _("unchanged"), _("changed by"), _("bits under mask equal"),
    };
    const char *cmps[MEMSEARCH_CMP_COUNT] = { _("value"), _("previous"), _("first") };
    bool started = s_sess && memsearch_started(s_sess);

    ui_form_section(_("Filter"));
    ui_form_disabled_begin(!started);
    ui_form_row(_("Keep values"));
    if (ui_combo("##ms_op", &s_op, ops, MEMSEARCH_OP_COUNT)) {
        switch ((en_MEMSEARCH_OP) s_op) {
            case MEMSEARCH_OP_INC: case MEMSEARCH_OP_DEC: case MEMSEARCH_OP_INC_BY:
            case MEMSEARCH_OP_DEC_BY: case MEMSEARCH_OP_CHANGED: case MEMSEARCH_OP_UNCHANGED:
            case MEMSEARCH_OP_CHANGED_BY:
                if (s_cmp == MEMSEARCH_CMP_VALUE) s_cmp = MEMSEARCH_CMP_PREVIOUS;
                break;
            case MEMSEARCH_OP_BETWEEN:
                s_cmp = MEMSEARCH_CMP_VALUE;
                break;
            default:
                break;
        }
    }
    en_MEMSEARCH_OP op = (en_MEMSEARCH_OP) s_op;
    bool needs_value = !(op == MEMSEARCH_OP_INC || op == MEMSEARCH_OP_DEC
                         || op == MEMSEARCH_OP_CHANGED || op == MEMSEARCH_OP_UNCHANGED);
    bool diff = (op == MEMSEARCH_OP_INC_BY || op == MEMSEARCH_OP_DEC_BY || op == MEMSEARCH_OP_CHANGED_BY);
    ui_form_row(_("Compared with"));
    ui_combo("##ms_cmp", &s_cmp, cmps, MEMSEARCH_CMP_COUNT);
    if (needs_value && (s_cmp == MEMSEARCH_CMP_VALUE || diff)) {
        ui_form_row(diff ? _("Difference") : _("Value"));
        UiMonoFontScope mono;
        ImGui::InputScalar("##ms_value", ImGuiDataType_S64, &s_value);
    }
    if (op == MEMSEARCH_OP_BETWEEN) {
        ui_form_row(_("and"));
        UiMonoFontScope mono;
        ImGui::InputScalar("##ms_value2", ImGuiDataType_S64, &s_value2);
    }
    if (op == MEMSEARCH_OP_MASK_EQ) {
        unsigned int mask = s_mask;
        ui_form_row(_("Mask"));
        if (ui_hex_field_prefixed("##ms_mask", &mask, 8)) s_mask = mask;
    }
    if (op == MEMSEARCH_OP_INC_BY || op == MEMSEARCH_OP_DEC_BY) {
        ui_form_hint(_("Arithmetic without wrap-around: an u8 going 0x00 -> 0xFF is not \"decreased by 1\"."));
    }
    ui_form_row_nolabel();
    ui_checkbox(_L("Not"), &s_negate);
    ui_tooltip(_("Keep the candidates the condition does NOT hold for."));
    ui_form_row_nolabel();
    ui_checkbox(_L("Take new sample"), &s_take_sample);
    ui_tooltip(_("On: sample first and compare it with the previous sample. Off: compare the last "
                 "sample with the one before it."));
    ui_form_row_nolabel();
    ui_checkbox(_L("Preview"), &s_preview);
    ui_tooltip(_("Mark the candidates the filter would remove, using the last sample (no new sample)."));
    ui_form_row_wide();
    if (ui_button_icon(_L("Apply Filter##ms_apply"), ICON_LC_FUNNEL, UI_BUTTON_DEFAULT, floorf(ImGui::GetContentRegionAvail().x))) ms_filter();
    ui_test_mark("ms.apply");
    ui_tooltip(_("Remove the candidates the condition does not hold for."));
    ui_form_disabled_end();
}


/** @brief Levý panel: formulář o dvou oddílech (Search in, Filter); smí rolovat svisle. */
static void ms_left_panel(void) {
    const char *labels[] = {
        _("Space"), _("Type"), _("Bytes"), _("Byte order"), _("Digits"), _("Keep values"),
        _("Compared with"), _("Value"), _("Difference"), _("and"), _("Mask"),
    };
    if (!ui_form_begin("ms_form", labels, (int) (sizeof(labels) / sizeof(labels[0])))) return;
    ms_form_search_in();
    ms_form_filter();
    ui_form_end();
}


/** @brief Lišta pravého panelu: Sample, Undo, Redo a vpravo počet kandidátů, krok a snímek vzorku. */
static void ms_toolbar(void) {
    bool started = s_sess && memsearch_started(s_sess);
    bool can_undo = s_sess && memsearch_undo_depth(s_sess) > 0;
    bool can_redo = s_sess && memsearch_redo_depth(s_sess) > 0;
    ui_toolbar_begin("ms_toolbar");
    if (ui_toolbar_button(_L("Sample##ms_sample"), ICON_LC_CAMERA, started,
                          _("New sample without filtering; filter then with \"Take new sample\" off."))) {
        ms_sample();
    }
    if (ui_toolbar_button(_L("Undo##ms_undo"), ICON_LC_UNDO_2, can_undo, _("Take back the last step."))) {
        if (memsearch_undo(s_sess)) ms_message(false, _("Step undone."));
    }
    ui_test_mark("ms.undo");
    if (ui_toolbar_button(_L("Redo##ms_redo"), ICON_LC_REDO_2, can_redo, _("Repeat the step taken back by Undo."))) {
        if (memsearch_redo(s_sess)) ms_message(false, _("Step redone."));
    }
    ui_toolbar_right();
    if (started) {
        char t[96];
        std::snprintf(t, sizeof(t), _("%llu candidates"), (unsigned long long) memsearch_candidate_count(s_sess));
        ui_toolbar_text(t);
        std::snprintf(t, sizeof(t), _("step %u, frame %llu"), memsearch_step(s_sess), (unsigned long long) memsearch_sample_frame(s_sess));
        ui_toolbar_text(t);
    }
    ui_toolbar_end();
}


/** @brief Potvrzovací modál nového hledání nad běžícím sezením. */
static void ms_modals(void) {
    char text[320];
    std::snprintf(text, sizeof(text), _("The current search (%llu candidates, step %u) and its undo history will be discarded."),
                  s_sess ? (unsigned long long) memsearch_candidate_count(s_sess) : 0ULL, s_sess ? memsearch_step(s_sess) : 0u);
    if (ui_confirm_modal("ms_confirm_new", &s_confirm_new, _("Start a New Search?"), text, _L("New Search##ms_confirm_new_yes"), true) == 1)
        ms_new_search();
}


extern "C" long long memsearch_window_test_candidates(void) {
    if (!s_sess || !memsearch_started(s_sess)) return -1;
    return (long long) memsearch_candidate_count(s_sess);
}


extern "C" const char *memsearch_window_test_message(void) {
    return s_msg;
}


extern "C" void memsearch_window_render(bool *p_open) {
    if (!p_open || !*p_open) return;
    const st_UI_WINDOW_SPEC spec = {_("Memory Search###memsearch_window"), "memsearch_window", MS_WIN_W, MS_WIN_H, MS_WIN_MIN_W, MS_WIN_MIN_H,
                                    ImGuiWindowFlags_NoCollapse, UI_WINDOW_PLACE_NONE, UI_WINDOW_KIND_TOOL};
    if (!ui_window_begin(&spec, p_open)) {
        ui_window_end();
        return;
    }
    const float body_h = -ui_statusline_height();
    /* levý panel pevné šířky s vlastním svislým posuvem */
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui_px(MS_LEFT_PAD), ui_px(MS_LEFT_PAD)));
    if (ImGui::BeginChild("##ms_left", ImVec2(ui_px(MS_LEFT_W), body_h), ImGuiChildFlags_AlwaysUseWindowPadding)) ms_left_panel();
    ImGui::EndChild();
    ImGui::PopStyleVar();
    /* dělicí linka mezi panely */
    const ImVec2 lmin = ImGui::GetItemRectMin(), lmax = ImGui::GetItemRectMax();
    const float gap = ui_px(UI_ROW_GAP);
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(floorf(lmax.x + gap * 0.5f), lmin.y), ImVec2(floorf(lmax.x + gap * 0.5f) + ui_border_px(), lmax.y),
                                              ui_col(UI_COL_BORDER));
    ImGui::SameLine(0.0f, gap + ui_border_px());
    if (ImGui::BeginChild("##ms_right", ImVec2(0.0f, body_h))) {
        ms_toolbar();
        ms_table();
    }
    ImGui::EndChild();
    ui_statusline(s_msg, s_msg_error, NULL);
    ms_modals();
    ui_window_end();
}


extern "C" void memsearch_window_register_persistence(void *cmod_void) {
    if (!cmod_void) return;
    st_CFGMODULE *cmod = (st_CFGMODULE *) cmod_void;
    st_CFGELEMENT *elm;

    elm = cfgmodule_register_new_element(cmod, (char *) "space", CFGENTYPE_UNSIGNED,
                                         (int) MEMSEARCH_PRESET_RAM, 0, (int) MEMSEARCH_PRESET_COUNT - 1);
    cfgelement_set_handlers(elm, (void *) &s_p_space, (void *) &s_p_space);
    elm = cfgmodule_register_new_element(cmod, (char *) "type", CFGENTYPE_UNSIGNED, 0, 0, MS_TYPE_COUNT - 1);
    cfgelement_set_handlers(elm, (void *) &s_p_type, (void *) &s_p_type);
    elm = cfgmodule_register_new_element(cmod, (char *) "width", CFGENTYPE_UNSIGNED, 2, 1, MEMSEARCH_MAX_WIDTH);
    cfgelement_set_handlers(elm, (void *) &s_p_width, (void *) &s_p_width);
    elm = cfgmodule_register_new_element(cmod, (char *) "big_endian", CFGENTYPE_BOOL, 0);
    cfgelement_set_handlers(elm, (void *) &s_p_big_endian, (void *) &s_p_big_endian);
    elm = cfgmodule_register_new_element(cmod, (char *) "aligned", CFGENTYPE_BOOL, 0);
    cfgelement_set_handlers(elm, (void *) &s_p_aligned, (void *) &s_p_aligned);
    elm = cfgmodule_register_new_element(cmod, (char *) "digit_encoding", CFGENTYPE_UNSIGNED,
                                         (int) MEMSEARCH_DIGITS_DISPLAY, 0, (int) MEMSEARCH_DIGITS_COUNT - 1);
    cfgelement_set_handlers(elm, (void *) &s_p_digit_enc, (void *) &s_p_digit_enc);
    elm = cfgmodule_register_new_element(cmod, (char *) "leading_space", CFGENTYPE_BOOL, 1);
    cfgelement_set_handlers(elm, (void *) &s_p_leading_space, (void *) &s_p_leading_space);
    elm = cfgmodule_register_new_element(cmod, (char *) "allow_large", CFGENTYPE_BOOL, 0);
    cfgelement_set_handlers(elm, (void *) &s_p_allow_large, (void *) &s_p_allow_large);
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
