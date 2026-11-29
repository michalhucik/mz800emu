/**
 * @file autotype_window.cpp
 * @brief Okno s textovým bufferem pro automatické psaní do emulátoru
 *
 * Uživatel napíše text, který se automaticky "napíše" do emulátoru
 * simulací stisku kláves na klávesnicové matici PIO8255.
 * Obsahuje nastavení časování (key down/key up prodlevy v ms).
 *
 * Skladba okna: lišta (hlavní tlačítko, prodlevy Key down a Key up jako
 * číselná pole s kroky), textové pole přes zbytek okna, tenký ukazatel
 * průběhu a stavový řádek (počet znaků, počet napsaných, procenta).
 * Výchozí a nejmenší šířka okna se počítá z lišty, aby se vešla v každém
 * jazyce.
 */

#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "main.h"
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>
#include <math.h>
#include <float.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/auto_layout.h"

// Lokalizace
#include "i18n.h"

extern "C"
{
#include "hw-generic/pio8255/pio8255.h"
#include "emulator/replay.h"
}

/* Stav autotype okna */
static char s_text_buffer[4096] = "";
static int s_kd_ms = 20;       /* Key down prodleva v ms */
static int s_ku_ms = 20;       /* Key up prodleva v ms */
static bool s_autotype_active = false;
static char s_error_msg[256] = "";
static int s_typed_bytes = 0;   /* Počet již zpracovaných bajtů */
static int s_gen_before = 0;    /* Generace autotype před aktivací (pio8255_autotype_progress()); emu vlákno ho spustí až na hranici snímku */

/** @brief Nejmenší prodleva Key down a Key up v ms. */
#define AUTOTYPE_DELAY_MIN 0
/** @brief Největší prodleva Key down a Key up v ms. */
#define AUTOTYPE_DELAY_MAX 100
/** @brief Krok tlačítek prodlevy při drženém Ctrl (běžný krok je 1). */
#define AUTOTYPE_DELAY_STEP_FAST 10
/** @brief Jednotka prodlev zobrazená za číselným polem. */
#define AUTOTYPE_UNIT_MS "ms"
/** @brief Nejmenší výchozí šířka okna v logických px (skutečná se počítá z lišty). */
#define AUTOTYPE_WIN_MIN_W 420.0f
/** @brief Výchozí výška okna v logických px. */
#define AUTOTYPE_WIN_H 380.0f
/** @brief Nejmenší výška okna v logických px. */
#define AUTOTYPE_WIN_MIN_H 220.0f
/** @brief Nejmenší výška textového pole v logických px. */
#define AUTOTYPE_TEXT_MIN_H 60.0f

/* Validace textu — kontrola, zda všechny znaky mají mapování v matici */
static bool validate_text(const char *text) {
    s_error_msg[0] = '\0';

    for (int i = 0; text[i] != '\0'; i++) {
        char c = text[i];

        /* Přeskočit newline — ten se mapuje jako Enter */
        if (c == '\n' || c == '\r') continue;

        uint8_t ret;
        bool ret_shift;
        if (pio8255_autotype_get_matrix(c, &ret, &ret_shift) == -1) {
            snprintf(s_error_msg, sizeof(s_error_msg),
                     "%s %d: '%c' (0x%02X)",
                     _("Invalid character at position"), i + 1, c, (uint8_t)c);
            return false;
        }
    }
    return true;
}

/* Aktivace autotypu */
static void activate_autotype(void) {
    if (s_text_buffer[0] == '\0') return;

    if (!validate_text(s_text_buffer)) return;

    /* Prodlevy a text předat do PIO8255 (autotype engine si text převezme;
     * při záznamu vstupů až na hranici snímku jako kopii, při přehrávání
     * se zahodí - viz replay_host_autotype()). Změna prodlev za běhu
     * autotype se při záznamu / přehrávání neuplatní (byla by mimo
     * záznam). */
    pio8255_autotype_progress(&s_gen_before, NULL, NULL);
    replay_host_autotype(s_text_buffer, (double)s_kd_ms, (double)s_ku_ms);
    s_autotype_active = true;
    s_typed_bytes = 0;
    s_error_msg[0] = '\0';
}

/* Deaktivace autotypu */
static void deactivate_autotype(void) {
    replay_host_autotype(NULL, (double)s_kd_ms, (double)s_ku_ms);
    s_autotype_active = false;
}

/**
 * @brief Vykreslí text ve dvou barvách: už napsaná část hlavní barvou, zbývající zeleně (UI_COL_GREEN_TEXT).
 *
 * Text dělí na řádky podle znaku nového řádku; hranice mezi částmi smí
 * ležet uprostřed řádku.
 *
 * @param text         Celý text (UTF-8, ukončený nulou).
 * @param split_offset Počet už napsaných bajtů (ořízne se do délky textu).
 * @pre Uvnitř okna.
 */
static void render_colored_text(const char *text, int split_offset) {
    const ImU32 green = UI_COL_GREEN_TEXT;
    int total = (int)strlen(text);
    const char *end = text + total;
    const char *split = text + split_offset;
    if (split > end) split = end;
    if (split < text) split = text;

    const char *p = text;

    /* Zpracování po řádcích */
    while (true) {
        /* Najít konec aktuálního řádku */
        const char *nl = p;
        while (nl < end && *nl != '\n') nl++;

        if (p >= split) {
            /* Celý řádek je čekající (zelený) */
            ImGui::PushStyleColor(ImGuiCol_Text, green);
            if (nl > p)
                ImGui::TextUnformatted(p, nl);
            else
                ImGui::TextUnformatted("");
            ImGui::PopStyleColor();
        } else if (split >= nl) {
            /* Celý řádek je napsaný (normální barva) */
            if (nl > p)
                ImGui::TextUnformatted(p, nl);
            else
                ImGui::TextUnformatted("");
        } else {
            /* Řádek je rozdělen — část napsaná, část čekající */
            if (split > p)
                ImGui::TextUnformatted(p, split);
            ImGui::SameLine(0, 0);
            ImGui::PushStyleColor(ImGuiCol_Text, green);
            if (nl > split)
                ImGui::TextUnformatted(split, nl);
            else
                ImGui::TextUnformatted("");
            ImGui::PopStyleColor();
        }

        if (nl >= end) break;
        p = nl + 1;
    }
}

/**
 * @brief Rozměry lišty okna (tlačítko a dvě číselná pole), z nichž se počítá i výchozí šířka okna.
 *
 * Invarianty: `total_w == button_w + group_gap + down_w + group_gap + up_w`.
 */
typedef struct {
    float button_w;  /**< šířka hlavního tlačítka (širší z popisků "Autotype!" a "Stop!" s ikonou) */
    float field_w;   /**< šířka textové části číselného pole */
    float down_w;    /**< šířka skupiny "Key down": popisek, mezera, pole s jednotkou */
    float up_w;      /**< šířka skupiny "Key up" */
    float group_gap; /**< mezera mezi skupinami */
    float label_gap; /**< mezera mezi popiskem a polem */
    float total_w;   /**< šířka celé lišty */
} st_AUTOTYPE_TOOLBAR;

/**
 * @brief Spočítá rozměry lišty z přeložených popisků při současném měřítku UI.
 * @param start_label Přeložený popisek "Autotype!".
 * @param stop_label  Přeložený popisek "Stop!".
 * @param down_label  Přeložený popisek "Key down".
 * @param up_label    Přeložený popisek "Key up".
 * @return Rozměry v pixelech.
 * @pre Uvnitř snímku ImGui (měří se základním písmem; smí být mimo okno).
 */
static st_AUTOTYPE_TOOLBAR autotype_toolbar_measure(const char *start_label, const char *stop_label, const char *down_label,
                                                    const char *up_label) {
    st_AUTOTYPE_TOOLBAR t;
    const float w1 = ui_button_icon_fit_width(start_label, ICON_LC_KEYBOARD);
    const float w2 = ui_button_icon_fit_width(stop_label, ICON_LC_KEYBOARD);
    t.button_w = (w1 > w2) ? w1 : w2;
    t.field_w = ui_stepper_field_width(AUTOTYPE_DELAY_MIN, AUTOTYPE_DELAY_MAX);
    t.group_gap = ui_px(UI_GROUP_GAP);
    t.label_gap = ui_px(UI_ROW_GAP);
    const float stepper_w = ui_stepper_width(t.field_w, AUTOTYPE_UNIT_MS);
    t.down_w = ceilf(ImGui::CalcTextSize(down_label).x) + t.label_gap + stepper_w;
    t.up_w = ceilf(ImGui::CalcTextSize(up_label).x) + t.label_gap + stepper_w;
    t.total_w = t.button_w + t.group_gap + t.down_w + t.group_gap + t.up_w;
    return t;
}

/**
 * @brief Skupina lišty: popisek vedlejší barvou a číselné pole 0 až 100 s jednotkou "ms".
 *
 * Změněná prodleva se za běhu autotypu hned předá emulaci
 * (replay_host_autotype_delays()), stejně jako dřív.
 *
 * @param id      ID číselného pole.
 * @param label   Přeložený popisek.
 * @param value   Prodleva v ms; mění se na místě.
 * @param toolbar Rozměry lišty.
 * @pre Uvnitř okna, platí rozestupy ui_layout_push().
 */
static void autotype_delay_group(const char *id, const char *label, int *value, const st_AUTOTYPE_TOOLBAR *toolbar) {
    /* účaří popisku přesně na text pole: předchozí skupina na řádku (jednotka malým písmem) ho posunula níž,
     * ImGui::AlignTextToFramePadding() by posun jen zvětšoval */
    ImGui::GetCurrentWindow()->DC.CurrLineTextBaseOffset = ImGui::GetStyle().FramePadding.y;
    ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_TEXT_SECONDARY);
    ImGui::TextUnformatted(label);
    ImGui::PopStyleColor();
    ImGui::SameLine(0.0f, toolbar->label_gap);
    if (ui_stepper_int_ex(id, value, AUTOTYPE_DELAY_MIN, AUTOTYPE_DELAY_MAX, 1, AUTOTYPE_DELAY_STEP_FAST, toolbar->field_w,
                          AUTOTYPE_UNIT_MS)) {
        if (s_autotype_active) {
            replay_host_autotype_delays((double)s_kd_ms, (double)s_ku_ms);
        }
    }
}

extern "C" void imgui_autotype_window(bool *p_open) {
    if (!*p_open) {
        return;
    }

    /* Průběh autotypu z atomických čítačů emulace (text vlastní emu vlákno,
     * okno ho nečte). Konec nastaví emulace sama na konci textu nebo při
     * zastavení. Dokud se generace nezměnila, autotype ještě čeká na
     * spuštění v emu vlákně. */
    if (s_autotype_active) {
        int gen, done_gen, typed;
        pio8255_autotype_progress(&gen, &done_gen, &typed);
        int total = (int)strlen(s_text_buffer);
        if (gen != s_gen_before) {
            s_typed_bytes = typed;
            if (s_typed_bytes < 0) s_typed_bytes = 0;
            if (s_typed_bytes > total) s_typed_bytes = total;
            if (done_gen == gen) s_autotype_active = false;
        }
    }

    const char *autotype_label = _("Autotype!");
    const char *stop_label = _("Stop!");
    const char *down_label = _("Key down");
    const char *up_label = _("Key up");

    /* Výchozí a nejmenší šířka okna: do okna se musí vejít celá lišta v každém jazyce. */
    const st_AUTOTYPE_TOOLBAR toolbar = autotype_toolbar_measure(autotype_label, stop_label, down_label, up_label);
    const float scale = ui_px(1000.0f) / 1000.0f;
    float win_w = ceilf((toolbar.total_w + 2.0f * ui_px(UI_WINDOW_PAD)) / scale) + 1.0f;
    if (win_w < AUTOTYPE_WIN_MIN_W) win_w = AUTOTYPE_WIN_MIN_W;

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse;

    const st_UI_WINDOW_SPEC win_spec = { _("Autotype Buffer"), "Autotype Buffer##Autotype Buffer", win_w, AUTOTYPE_WIN_H,
                                         win_w, AUTOTYPE_WIN_MIN_H, flags, UI_WINDOW_PLACE_PORTRAIT, UI_WINDOW_KIND_FORM };
    if (ui_window_begin(&win_spec, p_open)) {
        const float gap = ui_px(UI_ROW_GAP);

        /* Lišta: hlavní tlačítko vlevo, prodlevy Key down a Key up vpravo */
        ui_layout_push();
        {
            bool is_empty = (s_text_buffer[0] == '\0');
            bool was_active = s_autotype_active;
            const float x0 = ImGui::GetCursorPosX();
            const float right = x0 + floorf(ImGui::GetContentRegionAvail().x);

            /* Tlačítko nelze aktivovat s prázdným bufferem */
            if (is_empty && !was_active) {
                ImGui::BeginDisabled();
            }
            char btn_label[160];
            snprintf(btn_label, sizeof(btn_label), "%s###autotype_toggle", was_active ? stop_label : autotype_label);
            if (ui_button_icon(btn_label, ICON_LC_KEYBOARD, was_active ? UI_BUTTON_RUNNING : UI_BUTTON_PRIMARY, toolbar.button_w)) {
                if (!s_autotype_active) {
                    activate_autotype();
                } else {
                    deactivate_autotype();
                }
            }
            if (is_empty && !was_active) {
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    ui_tooltip_show(_("Text buffer is empty"));
                }
            }

            /* prodlevy zarovnané k pravému okraji; v užším okně navazují za tlačítkem */
            float groups_x = right - (toolbar.down_w + toolbar.group_gap + toolbar.up_w);
            const float after_button = x0 + toolbar.button_w + toolbar.group_gap;
            if (groups_x < after_button) groups_x = after_button;
            ImGui::SameLine(groups_x);
            autotype_delay_group("##kd", down_label, &s_kd_ms, &toolbar);
            ImGui::SameLine(0.0f, toolbar.group_gap);
            autotype_delay_group("##ku", up_label, &s_ku_ms, &toolbar);
        }
        ui_layout_pop();

        /* Výška pod textem: ukazatel průběhu, stavový řádek a případná chybová hláška */
        ImGui::PushFont(NULL, UI_FONT_SMALL);
        const float small_h = ceilf(ImGui::GetFontSize());
        float error_h = 0.0f;
        if (s_error_msg[0] != '\0') {
            error_h = gap + ceilf(ImGui::CalcTextSize(s_error_msg, NULL, false, ImGui::GetContentRegionAvail().x).y);
        }
        ImGui::PopFont();
        const float status_height = gap + ui_px(UI_PROGRESS_THIN_H) + gap + small_h + error_h;

        /* Textový editor / barevné zobrazení */
        ui_gap(UI_ROW_GAP);
        float text_h = ImGui::GetContentRegionAvail().y - status_height;
        if (text_h < ui_px(AUTOTYPE_TEXT_MIN_H)) text_h = ui_px(AUTOTYPE_TEXT_MIN_H);
        ImVec2 text_size = ImVec2(-FLT_MIN, floorf(text_h));

        ImGui::PushStyleColor(ImGuiCol_FrameBg, UI_COL_CARD);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, ui_px(UI_RADIUS_CONTROL));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ui_px(UI_CONTROL_PAD_X), ui_px(UI_CONTROL_PAD_X * 0.75f)));
        if (s_autotype_active) {
            /* Během autotypu: barevné zobrazení v child window */
            if (ImGui::BeginChild("##autotype_display", text_size,
                                  ImGuiChildFlags_FrameStyle)) {
                render_colored_text(s_text_buffer, s_typed_bytes);
            }
            ImGui::EndChild();
        } else {
            /* Editovatelný text buffer; prázdný ukazuje zástupný text (InputTextEx() ho umí i u víceřádkového pole) */
            ImGuiInputTextFlags text_flags = ImGuiInputTextFlags_AllowTabInput | ImGuiInputTextFlags_Multiline;
            ImGui::InputTextEx("##autotype_text", _("Type or paste the text to be typed into the emulated computer"),
                               s_text_buffer, (int)sizeof(s_text_buffer), text_size, text_flags);
            /* Kliknutí do editoru — reset počítadla a progressbaru */
            if (ImGui::IsItemActive()) {
                s_typed_bytes = 0;
            }
        }
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor();

        /* Ukazatel průběhu — plná šířka okna */
        int total_bytes = (int)strlen(s_text_buffer);
        float progress = (total_bytes > 0) ? (float)s_typed_bytes / (float)total_bytes : 0.0f;
        ui_gap(UI_ROW_GAP);
        ui_progress_thin(progress);

        /* Stavový řádek: Characters a Typed vlevo, procenta vpravo */
        ui_gap(UI_ROW_GAP);
        ImGui::PushFont(NULL, UI_FONT_SMALL);
        {
            char num[32];
            const float right = ImGui::GetCursorPosX() + floorf(ImGui::GetContentRegionAvail().x);
            const struct {
                const char *name;
                int value;
            } items[2] = { { _("Characters"), total_bytes }, { _("Typed"), s_typed_bytes } };
            for (int i = 0; i < 2; i++) {
                if (i > 0) ImGui::SameLine(0.0f, ui_px(UI_GROUP_GAP));
                ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_TEXT_SECONDARY);
                ImGui::TextUnformatted(items[i].name);
                ImGui::PopStyleColor();
                ImGui::SameLine(0.0f, gap);
                snprintf(num, sizeof(num), "%d", items[i].value);
                UiMonoFontScope mono;
                ImGui::TextUnformatted(num);
            }
            snprintf(num, sizeof(num), "%d %%", (int)(progress * 100.0f + 0.5f));
            UiMonoFontScope mono;
            const float pct_w = ceilf(ImGui::CalcTextSize(num).x);
            ImGui::SameLine(0.0f, ui_px(UI_GROUP_GAP));
            if (right - pct_w > ImGui::GetCursorPosX()) ImGui::SetCursorPosX(right - pct_w);
            ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_TEXT_SECONDARY);
            ImGui::TextUnformatted(num);
            ImGui::PopStyleColor();
        }

        /* Chybová hláška */
        if (s_error_msg[0] != '\0') {
            ui_gap(UI_ROW_GAP);
            ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_RED_TEXT);
            ImGui::TextWrapped("%s", s_error_msg);
            ImGui::PopStyleColor();
        }
        ImGui::PopFont();
    }
    ui_window_end();
}
