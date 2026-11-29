/**
 * @file   vars_window.cpp
 * @brief  Okno "Variables": uživatelské proměnné `$jmeno` chytrých breakpointů.
 *
 * Rozvržení shora dolů (vzor tabulkového nástroje, ui_table_tool.h):
 * - nabídková lišta: "File" (Save, Save As..., Load..., Merge..., Clear All...) a "Edit" (Set 0, +1, -1, Set...,
 *   Clear Values...);
 * - nástrojová lišta: Add, filtr s počtem, vpravo počet vybraných a hromadné akce Set 0, +1, -1, Set..., Delete;
 * - řádek formuláře přidání (jen po stisku Add);
 * - tabulka: výběr, Name, Value, Hex, Persist, Comment, smazání řádku; bez proměnných prázdný stav;
 * - stavový řádek s výsledkem poslední souborové akce.
 *
 * "Clear Values..." nuluje hodnoty (bp_vars_clear_all(), záznamy zůstávají),
 * "Clear All..." maže záznamy (bp_vars_clear_storage()).
 *
 * @par Vlákna
 * Jen UI vlákno. Úložiště proměnných (bp_vars.h) nemá zámek a zapisuje do
 * něj i emulační vlákno při zásahu breakpointu; okno čte i zapisuje přímo,
 * souběh není ošetřen (stav jádra, okno ho nemění).
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3), viz hlavička v breakpoints.h.
 */

#include "main.h"
#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <map>
#include <set>
#include <string>
#include <vector>

#include "libs/igfd/ImGuiFileDialog.h"
#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

#include "i18n.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_chip.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"

#include "vars_window.h"

extern "C" {
#include "emulator/debugger/bp_vars.h"
}

/** @brief Výchozí šířka okna v logických px. */
#define VARS_WIN_W 760.0f
/** @brief Výchozí výška okna v logických px. */
#define VARS_WIN_H 440.0f
/** @brief Nejmenší šířka okna v logických px. */
#define VARS_WIN_MIN_W 480.0f
/** @brief Nejmenší výška okna v logických px. */
#define VARS_WIN_MIN_H 240.0f
/** @brief Šířka pole filtru v logických px. */
#define VARS_FILTER_W 240.0f
/** @brief Výchozí šířka sloupce Name v logických px. */
#define VARS_COL_NAME_W 160.0f
/** @brief Výchozí šířka sloupců Value a Hex v logických px. */
#define VARS_COL_VALUE_W 96.0f
/** @brief Šířka pole Name ve formuláři přidání v logických px. */
#define VARS_ADD_NAME_W 140.0f
/** @brief Nejmenší šířka pole Comment ve formuláři přidání v logických px. */
#define VARS_ADD_COMMENT_MIN_W 80.0f
/** @brief Šířka pole hodnoty v okénku "Set..." v logických px. */
#define VARS_SET_FIELD_W 160.0f

/* ================================================================
 * Rozbor a formát hodnot
 * ================================================================ */

/**
 * @brief Rozebere hodnotu proměnné zapsanou jedním z podporovaných zápisů.
 *
 * Přijímá `42`, `-1`, `+7` (desítkově), `0x2A` a `#2A` (hex), `%101010`
 * (binárně); před předponou smí stát znaménko (`-0x2A`). Mezery a tabulátory
 * na začátku a na konci se ignorují.
 *
 * @param input Vstupní text; NULL = neplatný.
 * @param out   Výstup, zapisuje se jen při úspěchu; nesmí být NULL.
 * @return true = platný zápis v rozsahu 32bitového čísla se znaménkem.
 */
static bool vars_value_parse(const char *input, int32_t *out)
{
    if (!input || !out) return false;
    while (*input == ' ' || *input == '\t') input++;
    if (!*input) return false;

    bool negative = false;
    const char *p = input;
    if (*p == '+') p++;
    else if (*p == '-') {
        negative = true;
        p++;
    }

    int base = 10;
    if (*p == '#') {
        base = 16;
        p++;
    } else if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        base = 16;
        p += 2;
    } else if (*p == '%') {
        base = 2;
        p++;
    }
    if (!*p) return false;

    /* strtoll() je shovívavé (mezery, znaménko, předpona): číslice se ověřují předem */
    const char *body = p;
    for (; *body && *body != ' ' && *body != '\t'; body++) {
        const char c = *body;
        bool ok = false;
        if (base == 10) ok = (c >= '0' && c <= '9');
        else if (base == 16) ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        else ok = (c == '0' || c == '1');
        if (!ok) return false;
    }
    if (body == p) return false;
    while (*body == ' ' || *body == '\t') body++;
    if (*body) return false;

    errno = 0;
    long long val = strtoll(p, NULL, base);
    if (errno == ERANGE) return false;
    if (negative) val = -val;
    if (val > (long long)INT32_MAX || val < (long long)INT32_MIN) return false;
    *out = (int32_t)val;
    return true;
}

/**
 * @brief Rozebere hodnotu zapsanou do buňky sloupce Hex.
 *
 * Text bez předpony se čte jako hex číslice (sloupec je pojmenovaný Hex
 * a hodnotu ukazuje bez předpony), volitelně se znaménkem. Text
 * s předponou (`0x`, `#`, `%`) se čte jako ve vars_value_parse().
 *
 * @param input Vstupní text; NULL = neplatný.
 * @param out   Výstup, zapisuje se jen při úspěchu; nesmí být NULL.
 * @return true = platný zápis.
 */
static bool vars_hex_cell_parse(const char *input, int32_t *out)
{
    if (!input || !out) return false;
    const char *p = input;
    while (*p == ' ' || *p == '\t') p++;
    const char *sign = p;
    if (*p == '+' || *p == '-') p++;
    if (*p == '#' || *p == '%' || (p[0] == '0' && (p[1] == 'x' || p[1] == 'X'))) return vars_value_parse(input, out);
    /* bez předpony: doplnit ji a nechat rozebrat společným kódem */
    char buf[64];
    if (snprintf(buf, sizeof(buf), "%.*s0x%s", (int)(p - sign), sign, p) >= (int)sizeof(buf)) return false;
    return vars_value_parse(buf, out);
}

/**
 * @brief Zapíše hodnotu hexadecimálně bez předpony; zápornou jako znaménko a absolutní hodnotu.
 * @param value   Hodnota.
 * @param buf     Výstupní buffer.
 * @param bufsize Velikost bufferu (12 bajtů stačí).
 */
static void vars_value_format_hex(int32_t value, char *buf, size_t bufsize)
{
    if (!buf || bufsize == 0) return;
    /* negace přes 64 bitů: INT32_MIN nemá kladný protějšek ve 32 bitech */
    if (value < 0) snprintf(buf, bufsize, "-%X", (uint32_t)(-(int64_t)value));
    else snprintf(buf, bufsize, "%X", (uint32_t)value);
}

/* ================================================================
 * Stav okna
 * ================================================================ */

namespace {

/** @brief Sloupec, jehož buňka se právě upravuje. */
enum class VarsEditField { None, Name, Value, Hex, Comment };

/**
 * @brief Stav okna Variables mezi snímky.
 *
 * Invarianty: `editing_name` je prázdné právě tehdy, když `editing_field`
 * je None; `selected` drží jen jména (proměnná téhož jména smazaná
 * a znovu založená zůstává vybraná).
 */
struct VarsUiState {
    char filter[128] = ""; /**< text filtru (jméno a komentář) */

    bool add_form_open = false;                    /**< formulář přidání je rozbalený */
    bool add_focus_pending = false;                /**< po rozbalení dát fokus do pole Name */
    char add_name[BP_VAR_NAME_MAX + 1] = "";       /**< pole Name formuláře */
    char add_value[32] = "";                       /**< pole Value formuláře */
    char add_comment[BP_VAR_COMMENT_MAX + 1] = ""; /**< pole Comment formuláře */
    bool add_persist = true;                       /**< zaškrtávátko Persist formuláře */
    char add_error[160] = "";                      /**< chyba formuláře (přeložená) */

    std::string editing_name;                             /**< jméno proměnné s upravovanou buňkou */
    VarsEditField editing_field = VarsEditField::None;    /**< upravovaný sloupec */
    char edit_buffer[BP_VAR_COMMENT_MAX + 1] = "";        /**< text upravované buňky */
    bool edit_focus_pending = false;                      /**< dát fokus do pole úpravy */
    char edit_error[160] = "";                            /**< chyba úpravy (přeložená) */

    bool open_bulk_set = false;   /**< v tomto snímku otevřít okénko "Set..." */
    ImVec2 set_btn_min;           /**< levý horní roh tlačítka Set... z posledního kreslení lišty (px obrazovky) */
    ImVec2 set_btn_max;           /**< pravý dolní roh tlačítka Set... (px obrazovky); x <= 0 = lišta ještě nekreslena */
    char bulk_set_buf[64] = "";   /**< pole okénka "Set..." */
    char bulk_set_error[80] = ""; /**< chyba okénka "Set..." */

    std::set<std::string> selected;                /**< jména vybraných proměnných */
    std::map<std::string, st_UI_CHANGE> changes;   /**< paměť zvýraznění změny hodnoty podle jména */
    int last_frame = -1;                           /**< snímek posledního kreslení (ui_change_frame_gap()) */

    bool confirm_clear_all = false;       /**< modál "Clear All Variables?" */
    bool confirm_clear_values = false;    /**< modál "Clear All Values?" */
    bool confirm_delete_selected = false; /**< modál "Delete Selected Variables?" */
    bool confirm_load = false;            /**< modál "Replace All Variables?" */
    bool confirm_merge = false;           /**< modál "Merge Variables?" */
    std::string pending_load_path;        /**< soubor čekající na potvrzení nahrazení */
    std::string pending_merge_path;       /**< soubor čekající na volbu sloučení */

    char status[512] = "";     /**< text stavového řádku (přeložený) */
    bool status_error = false; /**< stavový řádek hlásí chybu */
};

} /* namespace */

/** @brief Stav okna. */
static VarsUiState g_vu;

/**
 * @brief Nastaví text stavového řádku.
 * @param error true = hláška je chyba (kreslí se červeně).
 * @param fmt   Formát printf (přeložený).
 */
static void vars_status(bool error, const char *fmt, ...) G_GNUC_PRINTF(2, 3);
static void vars_status(bool error, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_vu.status, sizeof(g_vu.status), fmt, ap);
    va_end(ap);
    g_vu.status_error = error;
}

/**
 * @brief Projde proměnná filtrem?
 * @param v Záznam proměnné.
 * @return true = jméno nebo komentář obsahuje text filtru (prázdný filtr propustí vše).
 */
static bool vars_filter_match(const bp_var_t *v)
{
    if (!g_vu.filter[0]) return true;
    if (ui_filter_match(g_vu.filter, v->name)) return true;
    return v->comment && ui_filter_match(g_vu.filter, v->comment);
}

/** @brief Ukončí úpravu buňky bez zápisu. */
static void vars_cancel_edit(void)
{
    g_vu.editing_name.clear();
    g_vu.editing_field = VarsEditField::None;
    g_vu.edit_buffer[0] = '\0';
    g_vu.edit_error[0] = '\0';
}

/** @brief Zapomene výběr, úpravu a paměti změn (po nahrazení nebo smazání všech proměnných). */
static void vars_forget_rows(void)
{
    g_vu.selected.clear();
    g_vu.changes.clear();
    vars_cancel_edit();
}

/** @brief Vyprázdní pole formuláře přidání. */
static void vars_add_form_reset(void)
{
    g_vu.add_name[0] = '\0';
    g_vu.add_value[0] = '\0';
    g_vu.add_comment[0] = '\0';
    g_vu.add_persist = true;
    g_vu.add_error[0] = '\0';
}

/** @brief Rozbalí formulář přidání a dá fokus do pole Name. */
static void vars_add_form_open(void)
{
    g_vu.add_form_open = true;
    g_vu.add_focus_pending = true;
}

/** @brief Sbalí formulář přidání a zahodí rozepsané hodnoty. */
static void vars_add_form_close(void)
{
    vars_add_form_reset();
    g_vu.add_form_open = false;
}

/**
 * @brief Existuje proměnná daného jména?
 * @param name Jméno bez `$`.
 * @return true = úložiště ji obsahuje.
 */
static bool vars_exists(const char *name)
{
    const size_t count = bp_vars_count();
    for (size_t i = 0; i < count; i++) {
        const bp_var_t *e = bp_vars_get_by_index(i);
        if (e && e->name && strcmp(e->name, name) == 0) return true;
    }
    return false;
}

/**
 * @brief Založí proměnnou z formuláře přidání.
 *
 * Při neplatném jménu, existujícím jménu nebo neplatné hodnotě nastaví
 * chybu formuláře a nic nezaloží. Prázdná hodnota znamená 0.
 *
 * @return true = proměnná byla založena a formulář vyprázdněn.
 */
static bool vars_add_form_submit(void)
{
    g_vu.add_error[0] = '\0';
    if (!bp_var_name_is_valid(g_vu.add_name)) {
        snprintf(g_vu.add_error, sizeof(g_vu.add_error), _("Invalid name (must match [a-zA-Z_][a-zA-Z0-9_]*, max %d chars)"),
                 BP_VAR_NAME_MAX);
        return false;
    }
    if (vars_exists(g_vu.add_name)) {
        snprintf(g_vu.add_error, sizeof(g_vu.add_error), _("Variable '$%s' already exists"), g_vu.add_name);
        return false;
    }
    int32_t value = 0;
    if (g_vu.add_value[0] && !vars_value_parse(g_vu.add_value, &value)) {
        snprintf(g_vu.add_error, sizeof(g_vu.add_error), "%s", _("Invalid value (use 42 / 0x2A / #2A / %101010)"));
        return false;
    }
    bp_var_set_full(g_vu.add_name, value, g_vu.add_comment[0] ? g_vu.add_comment : NULL, g_vu.add_persist);
    vars_add_form_reset();
    return true;
}

/**
 * @brief Začne úpravu buňky.
 * @param v     Záznam proměnné.
 * @param field Upravovaný sloupec.
 */
static void vars_begin_edit(const bp_var_t *v, VarsEditField field)
{
    g_vu.editing_name = v->name;
    g_vu.editing_field = field;
    g_vu.edit_focus_pending = true;
    g_vu.edit_error[0] = '\0';
    switch (field) {
        case VarsEditField::Name: snprintf(g_vu.edit_buffer, sizeof(g_vu.edit_buffer), "%s", v->name); break;
        case VarsEditField::Value: snprintf(g_vu.edit_buffer, sizeof(g_vu.edit_buffer), "%d", (int)v->value); break;
        /* stejný text, jaký buňka ukazuje: potvrzení beze změny tedy vždy projde */
        case VarsEditField::Hex: vars_value_format_hex(v->value, g_vu.edit_buffer, sizeof(g_vu.edit_buffer)); break;
        case VarsEditField::Comment: snprintf(g_vu.edit_buffer, sizeof(g_vu.edit_buffer), "%s", v->comment ? v->comment : ""); break;
        default: g_vu.edit_buffer[0] = '\0'; break;
    }
}

/**
 * @brief Zapíše upravovanou buňku do úložiště.
 *
 * Přejmenování = smazání staré a založení nové proměnné se stejnou
 * hodnotou, komentářem a příznakem; breakpointy, které se odkazují na
 * staré jméno, se nemění.
 *
 * @return true = zapsáno (nebo nebylo co zapsat) a úprava skončila;
 *         false = neplatný vstup, úprava pokračuje a edit_error nese důvod.
 */
static bool vars_apply_edit(void)
{
    if (g_vu.editing_name.empty()) return true;
    const char *name = g_vu.editing_name.c_str();

    if (g_vu.editing_field == VarsEditField::Value || g_vu.editing_field == VarsEditField::Hex) {
        int32_t parsed = 0;
        const bool ok = (g_vu.editing_field == VarsEditField::Hex) ? vars_hex_cell_parse(g_vu.edit_buffer, &parsed)
                                                                    : vars_value_parse(g_vu.edit_buffer, &parsed);
        if (!ok) {
            snprintf(g_vu.edit_error, sizeof(g_vu.edit_error), "%s",
                     (g_vu.editing_field == VarsEditField::Hex) ? _("Invalid format (use 2A / 0x2A / #2A / %101010)")
                                                                : _("Invalid format (use 42 / 0x2A / #2A / %101010)"));
            return false;
        }
        bp_var_set(name, parsed);
    } else if (g_vu.editing_field == VarsEditField::Name) {
        const char *new_name = g_vu.edit_buffer;
        if (strcmp(new_name, name) != 0) {
            if (!bp_var_name_is_valid(new_name)) {
                snprintf(g_vu.edit_error, sizeof(g_vu.edit_error), "%s", _("Invalid name (use [a-zA-Z_][a-zA-Z0-9_]*)"));
                return false;
            }
            if (vars_exists(new_name)) {
                snprintf(g_vu.edit_error, sizeof(g_vu.edit_error), "%s", _("Name already exists"));
                return false;
            }
            const int32_t old_value = bp_var_get(name);
            const char *old_cmt = bp_var_get_comment(name);
            const std::string saved_cmt = old_cmt ? old_cmt : "";
            const bool old_persist = bp_var_get_persist(name);
            bp_var_unset(name);
            bp_var_set(new_name, old_value);
            if (!saved_cmt.empty()) bp_var_set_comment(new_name, saved_cmt.c_str());
            bp_var_set_persist(new_name, old_persist);
            if (g_vu.selected.erase(name) > 0) g_vu.selected.insert(new_name);
            g_vu.changes.erase(name);
        }
    } else if (g_vu.editing_field == VarsEditField::Comment) {
        bp_var_set_comment(name, g_vu.edit_buffer[0] ? g_vu.edit_buffer : NULL);
    }
    vars_cancel_edit();
    return true;
}

/* ================================================================
 * Akce
 * ================================================================ */

/**
 * @brief Otevře souborový dialog okna.
 * @param key       Klíč dialogu (VarsSaveDialog, VarsLoadDialog, VarsMergeDialog).
 * @param title     Přeložený titulek.
 * @param filters   Filtr přípon.
 * @param overwrite true = dialog ukládání (s dotazem na přepsání).
 */
static void vars_open_file_dialog(const char *key, const char *title, const char *filters, bool overwrite)
{
    IGFD::FileDialogConfig config;
    char *def = bp_vars_default_filepath();
    config.path = def ? def : ".";
    config.countSelectionMax = 1;
    config.flags = ImGuiFileDialogFlags_Modal | ImGuiFileDialogFlags_DontShowHiddenFiles;
    if (overwrite) config.flags |= ImGuiFileDialogFlags_ConfirmOverwrite;
    imgui_filechooser_prepare_config(BASEUI_FCHOOSER_CAT_DBG_LISTS, config);
    ImGuiFileDialog::Instance()->OpenDialog(key, title, filters, config);
    if (def) g_free(def);
}

/**
 * @brief Uloží proměnné do souboru a výsledek napíše do stavového řádku.
 * @param path Cesta; NULL = výchozí soubor podle stroje.
 */
static void vars_action_save(const char *path)
{
    char errbuf[256] = {0};
    if (bp_vars_save_to_filepath(path, errbuf, sizeof(errbuf))) {
        char *def = path ? NULL : bp_vars_default_filepath();
        vars_status(false, _("Saved to %s"), path ? path : (def ? def : _("(default)")));
        if (def) g_free(def);
    } else {
        vars_status(true, _("Save failed: %s"), errbuf);
    }
}

/**
 * @brief Načte proměnné ze souboru a výsledek napíše do stavového řádku.
 * @param path Cesta k souboru.
 * @param mode Nahrazení, nebo sloučení (konflikt jmen přepsat, nebo přeskočit).
 */
static void vars_action_load(const char *path, en_BP_VARS_LOAD_MODE mode)
{
    char errbuf[256] = {0};
    const bool ok = bp_vars_load_from_filepath(path, mode, errbuf, sizeof(errbuf));
    if (mode == BP_VARS_LOAD_REPLACE) {
        if (ok) vars_status(false, _("Loaded from %s"), path);
        else vars_status(true, _("Load failed: %s"), errbuf);
        vars_forget_rows();
    } else if (!ok) {
        vars_status(true, _("Merge failed: %s"), errbuf);
    } else if (mode == BP_VARS_LOAD_MERGE_OVERWRITE) {
        vars_status(false, _("Merged (overwrite) from %s"), path);
    } else {
        vars_status(false, _("Merged (skip conflicts) from %s"), path);
    }
}

/**
 * @brief Přičte ke všem vybraným proměnným hodnotu.
 * @param delta Přírůstek (+1, -1).
 */
static void vars_bulk_add(int32_t delta)
{
    for (const auto &nm : g_vu.selected) bp_var_set(nm.c_str(), bp_var_get(nm.c_str()) + delta);
}

/**
 * @brief Nastaví všem vybraným proměnným hodnotu.
 * @param value Nová hodnota.
 */
static void vars_bulk_set(int32_t value)
{
    for (const auto &nm : g_vu.selected) bp_var_set(nm.c_str(), value);
}

/**
 * @brief Smaže jednu proměnnou a uklidí po ní stav okna.
 * @param name Jméno bez `$`.
 */
static void vars_delete_one(const std::string &name)
{
    g_vu.selected.erase(name);
    g_vu.changes.erase(name);
    if (g_vu.editing_name == name) vars_cancel_edit();
    bp_var_unset(name.c_str());
}

/** @brief Smaže všechny vybrané proměnné. */
static void vars_delete_selected(void)
{
    const std::vector<std::string> to_del(g_vu.selected.begin(), g_vu.selected.end());
    for (const auto &nm : to_del) vars_delete_one(nm);
    g_vu.selected.clear();
}

/** @brief Požadavek na smazání vybraných: jeden řádek hned, víc řádků s dotazem. */
static void vars_request_delete_selected(void)
{
    if (g_vu.selected.empty()) return;
    if (g_vu.selected.size() > 1) g_vu.confirm_delete_selected = true;
    else vars_delete_selected();
}

/** @brief Požadavek na otevření okénka "Set...". */
static void vars_request_bulk_set(void)
{
    g_vu.bulk_set_buf[0] = '\0';
    g_vu.bulk_set_error[0] = '\0';
    g_vu.open_bulk_set = true;
}

/* ================================================================
 * Části okna
 * ================================================================ */

/**
 * @brief Nabídková lišta okna: "File" a "Edit".
 * @param total_count Počet všech proměnných.
 */
static void vars_render_menubar(size_t total_count)
{
    if (!ui_tool_menubar_begin()) return;
    const bool has_sel = !g_vu.selected.empty();
    if (ImGui::BeginMenu(_L("File##vars_menu_file"))) {
        if (ImGui::MenuItem(_L("Save##vars_save"))) vars_action_save(NULL);
        ui_tooltip(_("Save to default per-arch .vars file (mz800.vars / mz1500.vars in cfg dir)."));
        if (ImGui::MenuItem(_L("Save As...##vars_saveas"))) vars_open_file_dialog("VarsSaveDialog", _("Save Variables As..."), ".vars", true);
        ui_tooltip(_("Save variables to a chosen file."));
        if (ImGui::MenuItem(_L("Load...##vars_loadfrom")))
            vars_open_file_dialog("VarsLoadDialog", _("Load Variables From..."), ".vars,.*", false);
        ui_tooltip(_("Replace current variables with file content."));
        if (ImGui::MenuItem(_L("Merge...##vars_merge")))
            vars_open_file_dialog("VarsMergeDialog", _("Merge Variables From..."), ".vars,.*", false);
        ui_tooltip(_("Add variables from file. On name conflict, you choose Overwrite or Skip."));
        ImGui::Separator();
        if (ImGui::MenuItem(_L("Clear All...##vars_clrall"), NULL, false, total_count > 0)) g_vu.confirm_clear_all = true;
        ui_tooltip(_("Delete ALL variable records."));
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(_L("Edit##vars_menu_edit"))) {
        if (ImGui::MenuItem(_L("Set 0##vars_m_zerosel"), NULL, false, has_sel)) vars_bulk_set(0);
        ui_tooltip(_("Reset selected variable values to 0."));
        if (ImGui::MenuItem(_L("+1##vars_m_incsel"), NULL, false, has_sel)) vars_bulk_add(1);
        ui_tooltip(_("Increment selected variable values by 1."));
        if (ImGui::MenuItem(_L("-1##vars_m_decsel"), NULL, false, has_sel)) vars_bulk_add(-1);
        ui_tooltip(_("Decrement selected variable values by 1."));
        if (ImGui::MenuItem(_L("Set...##vars_m_setsel"), NULL, false, has_sel)) vars_request_bulk_set();
        ui_tooltip(_("Set selected variables to specific value (IASM format: 42 / 0x2A / #2A / %101010)."));
        ImGui::Separator();
        if (ImGui::MenuItem(_L("Clear Values...##vars_clrval"), NULL, false, total_count > 0)) g_vu.confirm_clear_values = true;
        ui_tooltip(_("Reset all variable values to 0 (records remain)."));
        ImGui::EndMenu();
    }
    ui_tool_menubar_end();
}

/**
 * @brief Nástrojová lišta: Add, filtr, vpravo počet vybraných a hromadné akce.
 * @param visible_count Počet proměnných, které prošly filtrem.
 * @param total_count   Počet všech proměnných.
 */
static void vars_render_toolbar(size_t visible_count, size_t total_count)
{
    const bool has_sel = !g_vu.selected.empty();
    ui_toolbar_begin("vars_toolbar");
    if (ui_toolbar_button(_L("Add##varshdr_add"), ICON_LC_PLUS, true, _("Add a new variable (expands form below)."))) {
        if (g_vu.add_form_open) vars_add_form_close();
        else vars_add_form_open();
    }
    ui_filter_field("vars_filter", g_vu.filter, sizeof(g_vu.filter), _("Filter by name or comment"), visible_count, total_count,
                    VARS_FILTER_W);
    ui_tooltip(_("Filter matches variable name or comment (case-insensitive substring)."));

    ui_toolbar_right();
    char sel[64];
    snprintf(sel, sizeof(sel), _("%zu selected"), g_vu.selected.size());
    ui_toolbar_text(sel);
    if (ui_toolbar_button(_L("Set 0##vars_zerosel"), NULL, has_sel, _("Reset selected variable values to 0."))) vars_bulk_set(0);
    if (ui_toolbar_button(_L("+1##vars_incsel"), NULL, has_sel, _("Increment selected variable values by 1."))) vars_bulk_add(1);
    if (ui_toolbar_button(_L("-1##vars_decsel"), NULL, has_sel, _("Decrement selected variable values by 1."))) vars_bulk_add(-1);
    if (ui_toolbar_button(_L("Set...##vars_setsel"), NULL, has_sel,
                          _("Set selected variables to specific value (IASM format: 42 / 0x2A / #2A / %101010).")))
        vars_request_bulk_set();
    /* okénko "Set..." se otevírá pod tímto tlačítkem (i z nabídky Edit) */
    g_vu.set_btn_min = ImGui::GetItemRectMin();
    g_vu.set_btn_max = ImGui::GetItemRectMax();
    ui_test_mark("vars.set");
    if (ui_toolbar_button(_L("Delete##vars_delsel"), ICON_LC_TRASH_2, has_sel, _("Delete selected variables (asks first when more than one).")))
        vars_request_delete_selected();
    ui_toolbar_end();
}

/**
 * @brief Řádek formuláře přidání pod lištou: Name, Value, Persist, Comment, Cancel a Add.
 *
 * Enter v kterémkoli poli přidá, Esc (fokus ve formuláři) formulář zavře.
 * Chyba se píše červeně pod řádek.
 */
static void vars_render_add_form(void)
{
    if (!g_vu.add_form_open) return;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, UI_COL_CARD);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui_px(UI_ROW_GAP), ui_px(UI_ROW_GAP)));
    if (ImGui::BeginChild("##vars_add_form", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding)) {
        ui_layout_push();
        ImGui::PushStyleColor(ImGuiCol_FrameBg, UI_COL_PANEL);
        const float gap = ui_px(UI_ROW_GAP);
        const char *cancel_lbl = _L("Cancel##vars_add_cancel");
        const char *add_lbl = _L("Add##vars_add_ok");
        const char *persist_lbl = _L("Persist##vars_add_persist");
        const float buttons_w = ui_button_icon_fit_width(cancel_lbl, NULL) + gap + ui_button_icon_fit_width(add_lbl, NULL);
        bool submit = false;

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(_("Name"));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ui_px(VARS_ADD_NAME_W));
        if (g_vu.add_focus_pending) {
            ImGui::SetKeyboardFocusHere();
            g_vu.add_focus_pending = false;
        }
        {
            UiMonoFontScope mono;
            if (ImGui::InputText("##vars_add_name", g_vu.add_name, sizeof(g_vu.add_name), ImGuiInputTextFlags_EnterReturnsTrue)) submit = true;
        }
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(_("Value"));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ui_field_width("-0x7FFFFFFF"));
        {
            UiMonoFontScope mono;
            if (ImGui::InputTextWithHint("##vars_add_value", "0", g_vu.add_value, sizeof(g_vu.add_value), ImGuiInputTextFlags_EnterReturnsTrue))
                submit = true;
        }
        ImGui::SameLine();
        ui_checkbox(persist_lbl, &g_vu.add_persist);
        ui_tooltip(_("If unchecked, value is reset to 0 on each load (only name + comment persist)."));
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(_("Comment"));
        ImGui::SameLine();
        float comment_w = ImGui::GetContentRegionAvail().x - buttons_w - gap;
        if (comment_w < ui_px(VARS_ADD_COMMENT_MIN_W)) comment_w = ui_px(VARS_ADD_COMMENT_MIN_W);
        ImGui::SetNextItemWidth(comment_w);
        if (ImGui::InputText("##vars_add_comment", g_vu.add_comment, sizeof(g_vu.add_comment), ImGuiInputTextFlags_EnterReturnsTrue)) submit = true;
        ImGui::SameLine();
        const bool cancel = ui_button(cancel_lbl, UI_BUTTON_DEFAULT);
        ImGui::SameLine();
        if (ui_button(add_lbl, UI_BUTTON_PRIMARY)) submit = true;

        if (g_vu.add_error[0]) {
            ImGui::PushFont(NULL, UI_FONT_SMALL);
            ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_RED_TEXT);
            ImGui::TextWrapped("%s", g_vu.add_error);
            ImGui::PopStyleColor();
            ImGui::PopFont();
        }
        ImGui::PopStyleColor();
        ui_layout_pop();

        /* bez hierarchie popupů: Esc v dotazu nebo roletě nad oknem patří jim, formulář nezavírá */
        const bool esc = ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows | ImGuiFocusedFlags_NoPopupHierarchy) && ImGui::IsKeyPressed(ImGuiKey_Escape, false);
        if (submit) {
            if (vars_add_form_submit()) g_vu.add_form_open = false;
            else g_vu.add_focus_pending = true;
        } else if (cancel || esc) {
            vars_add_form_close();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

/**
 * @brief Pole úpravy buňky přes šířku buňky; Enter a ztráta fokusu zapíšou, Esc při fokusu v poli úpravu zruší.
 *
 * Chyba zápisu se píše červeně pod pole (u všech sloupců) a úprava pokračuje.
 *
 * @param mono true = neproporcionálním písmem.
 */
static void vars_render_edit_field(bool mono)
{
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (g_vu.edit_focus_pending) {
        ImGui::SetKeyboardFocusHere();
        g_vu.edit_focus_pending = false;
    }
    ImFont *font = mono ? ui_font_mono() : NULL;
    if (font) ImGui::PushFont(font, 0.0f);
    const bool enter = ImGui::InputText("##vars_edit", g_vu.edit_buffer, sizeof(g_vu.edit_buffer),
                                        ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    if (font) ImGui::PopFont();
    const bool deactivated = ImGui::IsItemDeactivated();
    if (enter) {
        if (!vars_apply_edit()) g_vu.edit_focus_pending = true;
    } else if (deactivated) {
        /* pole ztratilo fokus: Esc (zpracoval ho InputText tohoto pole) ruší, cokoli jiného zapisuje */
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) vars_cancel_edit();
        else if (!vars_apply_edit()) g_vu.edit_focus_pending = true;
    }
    if (g_vu.edit_error[0]) {
        ImGui::PushFont(NULL, UI_FONT_SMALL);
        ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_RED_TEXT);
        ImGui::TextWrapped("%s", g_vu.edit_error);
        ImGui::PopStyleColor();
        ImGui::PopFont();
    }
}

/**
 * @brief Vykreslí řádek tabulky pro jednu proměnnou.
 * @param idx            Index v úložišti.
 * @param pending_delete Výstup: jméno proměnné, u které uživatel stiskl křížek.
 * @return true = řádek se kreslil (prošel filtrem).
 */
static bool vars_render_row(size_t idx, std::string *pending_delete)
{
    const bp_var_t *v = bp_vars_get_by_index(idx);
    if (!v || !v->name || !vars_filter_match(v)) return false;

    /* kopie: zápis do úložiště během řádku může záznamy přesunout */
    const std::string row_name = v->name;
    const int32_t row_value = v->value;
    const std::string row_comment = v->comment ? v->comment : "";
    const bool row_persist = v->persist_value;
    bool selected = g_vu.selected.count(row_name) > 0;
    const bool editing = (g_vu.editing_name == row_name);
    const bool changed = ui_change_update(&g_vu.changes[row_name], (uint64_t)(uint32_t)row_value);
    bool dbl = false;

    ImGui::PushID((int)idx);
    ui_tool_table_row(selected);

    if (ui_checkbox("##vars_sel", &selected)) {
        if (selected) g_vu.selected.insert(row_name);
        else g_vu.selected.erase(row_name);
    }
    if (idx == 0) ui_test_mark("vars.row0_check");

    ImGui::TableSetColumnIndex(1);
    if (editing && g_vu.editing_field == VarsEditField::Name) {
        vars_render_edit_field(true);
    } else {
        char name_buf[BP_VAR_NAME_MAX + 4];
        snprintf(name_buf, sizeof(name_buf), "$%s", row_name.c_str());
        ui_tool_cell_text("##name", name_buf, UI_COL_TEXT, true, false, &dbl);
        ui_tooltip(_("Double-click to rename. Existing BPs with $oldname references stay unchanged (no refactor)."));
        if (dbl) vars_begin_edit(v, VarsEditField::Name);
    }

    ImGui::TableSetColumnIndex(2);
    if (editing && g_vu.editing_field == VarsEditField::Value) {
        vars_render_edit_field(true);
    } else {
        char val_buf[32];
        snprintf(val_buf, sizeof(val_buf), "%d", (int)row_value);
        ui_tool_cell_text("##value", val_buf, changed ? UI_COL_AMBER : UI_COL_TEXT, true, true, &dbl);
        ui_tooltip(_("Double-click to edit value (decimal or IASM format: 42 / 0x2A / #2A / %101010)."));
        if (dbl) vars_begin_edit(v, VarsEditField::Value);
    }

    ImGui::TableSetColumnIndex(3);
    if (editing && g_vu.editing_field == VarsEditField::Hex) {
        vars_render_edit_field(true);
    } else {
        char hex_buf[16];
        vars_value_format_hex(row_value, hex_buf, sizeof(hex_buf));
        ui_tool_cell_text("##hex", hex_buf, changed ? UI_COL_AMBER : UI_COL_TEXT_SECONDARY, true, true, &dbl);
        ui_tooltip(_("Double-click to edit value in hex (digits without prefix; 0x2A, #2A and %101010 are accepted too)."));
        if (dbl) vars_begin_edit(v, VarsEditField::Hex);
    }

    ImGui::TableSetColumnIndex(4);
    {
        /* zaškrtávátko na střed sloupce */
        const float off = floorf((ImGui::GetContentRegionAvail().x - ui_px(UI_CHECKBOX_SIZE)) * 0.5f);
        if (off > 0.0f) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + off);
        bool persist = row_persist;
        if (ui_checkbox("##vars_persist", &persist)) bp_var_set_persist(row_name.c_str(), persist);
        ui_tooltip(_("If unchecked, value is reset to 0 on each load (only name + comment persist)."));
    }

    ImGui::TableSetColumnIndex(5);
    if (editing && g_vu.editing_field == VarsEditField::Comment) {
        vars_render_edit_field(false);
    } else {
        const bool none = row_comment.empty();
        ui_tool_cell_text("##comment", none ? _("(none)") : row_comment.c_str(), none ? UI_COL_TEXT_SECONDARY : UI_COL_TEXT, false, false, &dbl);
        ui_tooltip(_("Double-click to edit comment (free text, max 256 chars)."));
        if (dbl) vars_begin_edit(v, VarsEditField::Comment);
    }

    ImGui::TableSetColumnIndex(6);
    if (ui_tool_icon_button("##vars_del_row", ICON_LC_X, "x", _("Delete this variable (no confirm).")) && pending_delete) *pending_delete = row_name;

    ImGui::PopID();
    return true;
}

/**
 * @brief Tabulka proměnných, nebo prázdný stav.
 * @param visible_count    Počet proměnných, které prošly filtrem.
 * @param visible_selected Počet vybraných mezi nimi.
 * @param total_count      Počet všech proměnných.
 */
static void vars_render_body(size_t visible_count, size_t visible_selected, size_t total_count)
{
    if (total_count == 0) {
        if (ui_empty_state(ICON_LC_VARIABLE, _("No variables yet"), _("Add one here, or set one from a breakpoint action (set $name = ...)."),
                           _L("Add Variable##vars_empty_add")))
            vars_add_form_open();
        return;
    }
    if (visible_count == 0) {
        if (ui_empty_state_ex(ICON_LC_SEARCH, _("No rows match the filter."), NULL, _L("Clear Filter##vars_empty_clear"), NULL)) g_vu.filter[0] = '\0';
        return;
    }
    if (!ui_tool_table_begin("###vars_tbl", 7, ImGuiTableFlags_NoSavedSettings)) return;
    const float box_w = ui_px(UI_CHECKBOX_SIZE);
    ImGui::TableSetupColumn("##sel", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoResize, box_w);
    ImGui::TableSetupColumn(_("Name"), ImGuiTableColumnFlags_WidthFixed, ui_px(VARS_COL_NAME_W));
    ImGui::TableSetupColumn(_("Value"), ImGuiTableColumnFlags_WidthFixed, ui_px(VARS_COL_VALUE_W));
    ImGui::TableSetupColumn(_("Hex"), ImGuiTableColumnFlags_WidthFixed, ui_px(VARS_COL_VALUE_W));
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    char persist_upper[64];
    ui_text_upper(persist_upper, sizeof(persist_upper), _("Persist"));
    const float persist_w = ImMax(ceilf(ImGui::CalcTextSize(persist_upper).x), box_w);
    ImGui::PopFont();
    ImGui::TableSetupColumn(_("Persist"), ImGuiTableColumnFlags_WidthFixed, persist_w);
    ImGui::TableSetupColumn(_("Comment"), ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableSetupColumn("##del", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoResize, ui_px(UI_CONTROL_H));
    ui_tool_table_headers();
    ImGui::TableSetColumnIndex(0);
    const int sel_all = ui_select_all_header("##vars_selall", visible_selected, visible_count);
    if (sel_all >= 0) {
        /* jen zobrazené řádky (jako dřív): výběr skrytých filtrem se nemění */
        for (size_t i = 0; i < total_count; i++) {
            const bp_var_t *v = bp_vars_get_by_index(i);
            if (!v || !v->name || !vars_filter_match(v)) continue;
            if (sel_all) g_vu.selected.insert(v->name);
            else g_vu.selected.erase(v->name);
        }
    }

    std::string pending_delete;
    /* úprava rozdělaná už před tímto snímkem (úprava započatá dvojklikem v tomto snímku se neposuzuje) */
    const std::string editing_before = g_vu.editing_name;
    bool edit_seen = false;
    for (size_t i = 0; i < total_count; i++) {
        const bp_var_t *v = bp_vars_get_by_index(i);
        if (v && v->name && !editing_before.empty() && editing_before == v->name && vars_filter_match(v)) edit_seen = true;
        vars_render_row(i, &pending_delete);
        if (!pending_delete.empty()) {
            /* úložiště se smazáním posune: zbytek řádků až v příštím snímku */
            vars_delete_one(pending_delete);
            edit_seen = true;
            break;
        }
    }
    /* upravovaný řádek zmizel (smazala ho akce breakpointu nebo ho skryl filtr): úpravu zahodit */
    if (!edit_seen && !editing_before.empty() && g_vu.editing_name == editing_before) vars_cancel_edit();
    ui_tool_table_end();
}

/**
 * @brief Okénko "Set...": hodnota pro všechny vybrané proměnné.
 *
 * Okénko se otevírá pod tlačítkem Set... lišty a pravým okrajem k jeho
 * pravému okraji, takže leží uvnitř okna Variables (tlačítko je v pravé
 * skupině lišty). Bez polohy by ho ImGui otevřelo u kurzoru, tedy vpravo
 * od tlačítka a přes pravý okraj okna.
 *
 * @pre Uvnitř okna Variables, po vykreslení lišty.
 */
static void vars_render_bulk_set_popup(void)
{
    if (g_vu.open_bulk_set) {
        ImGui::OpenPopup("###vars_bulk_set_popup");
        g_vu.open_bulk_set = false;
    }
    if (g_vu.set_btn_max.x > 0.0f)
        ImGui::SetNextWindowPos(ImVec2(g_vu.set_btn_max.x, g_vu.set_btn_max.y + ui_px(UI_ROW_GAP * 0.5f)), ImGuiCond_Appearing, ImVec2(1.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui_px(UI_WINDOW_PAD), ui_px(UI_WINDOW_PAD)));
    if (ImGui::BeginPopup("###vars_bulk_set_popup")) {
        ui_layout_push();
        ImGui::TextUnformatted(_("Set value for all selected:"));
        ImGui::SetNextItemWidth(ui_px(VARS_SET_FIELD_W));
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        bool submit;
        {
            UiMonoFontScope mono;
            submit = ImGui::InputText("###vars_bulk_set_input", g_vu.bulk_set_buf, sizeof(g_vu.bulk_set_buf), ImGuiInputTextFlags_EnterReturnsTrue);
        }
        ImGui::SameLine();
        if (ui_button(_L("Cancel##vars_bulk_set_cancel"), UI_BUTTON_DEFAULT)) ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        if (ui_button(_L("OK##vars_bulk_set_ok"), UI_BUTTON_PRIMARY)) submit = true;
        if (submit) {
            int32_t parsed = 0;
            if (!vars_value_parse(g_vu.bulk_set_buf, &parsed)) {
                snprintf(g_vu.bulk_set_error, sizeof(g_vu.bulk_set_error), "%s", _("Invalid format"));
            } else {
                vars_bulk_set(parsed);
                /* Enter, který hodnotu potvrdil, nesmí v tomto snímku dostat okno pod okénkem */
                ui_modal_consume_keys();
                ImGui::CloseCurrentPopup();
            }
        }
        if (g_vu.bulk_set_error[0]) {
            ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_RED_TEXT);
            ImGui::TextUnformatted(g_vu.bulk_set_error);
            ImGui::PopStyleColor();
        }
        ui_layout_pop();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}

/** @brief Potvrzovací modály okna (smazání, vynulování, nahrazení a sloučení ze souboru). */
static void vars_render_modals(void)
{
    char text[1024];

    snprintf(text, sizeof(text), _("Delete all %zu variables? This cannot be undone."), bp_vars_count());
    if (ui_confirm_modal("vars_confirm_clrall", &g_vu.confirm_clear_all, _("Clear All Variables?"), text, _L("Delete All##vars_confirm_clrall_yes"),
                         true) == 1) {
        bp_vars_clear_storage();
        vars_forget_rows();
    }

    if (ui_confirm_modal("vars_confirm_clrval", &g_vu.confirm_clear_values, _("Clear All Values?"),
                         _("Reset all variable values to 0?\nRecords (name, comment, persist flag) remain."),
                         _L("Reset Values##vars_confirm_clrval_yes"), true) == 1)
        bp_vars_clear_all();

    snprintf(text, sizeof(text), _("Delete %zu selected variable(s)?"), g_vu.selected.size());
    if (ui_confirm_modal("vars_confirm_delsel", &g_vu.confirm_delete_selected, _("Delete Selected Variables?"), text,
                         _L("Delete##vars_confirm_delsel_yes"), true) == 1)
        vars_delete_selected();

    char head[256];
    snprintf(head, sizeof(head), _("Replace current %zu variables with content of:"), bp_vars_count());
    snprintf(text, sizeof(text), "%s\n%s", head, g_vu.pending_load_path.c_str());
    const int load = ui_confirm_modal("vars_confirm_load", &g_vu.confirm_load, _("Replace All Variables?"), text, _L("Replace##vars_confirm_load_yes"), true);
    if (load == 1) vars_action_load(g_vu.pending_load_path.c_str(), BP_VARS_LOAD_REPLACE);
    if (load >= 0) g_vu.pending_load_path.clear();

    snprintf(text, sizeof(text), "%s\n%s\n\n%s", _("Merge from:"), g_vu.pending_merge_path.c_str(), _("On name conflict between existing and file:"));
    const char *choices[2] = {_L("Skip all##vars_merge_skip"), _L("Overwrite all##vars_merge_overwrite")};
    const int merge = ui_choice_modal("vars_confirm_merge", &g_vu.confirm_merge, _("Merge Variables?"), text, choices, 2, false);
    if (merge == 0) vars_action_load(g_vu.pending_merge_path.c_str(), BP_VARS_LOAD_MERGE_SKIP);
    else if (merge == 1) vars_action_load(g_vu.pending_merge_path.c_str(), BP_VARS_LOAD_MERGE_OVERWRITE);
    if (merge != -1) g_vu.pending_merge_path.clear();
}

/** @brief Souborové dialogy okna: výsledek uložení hned, načtení a sloučení až po potvrzení v modálu. */
static void vars_render_file_dialogs(void)
{
    ImGuiFileDialog *fd = ImGuiFileDialog::Instance();
    if (ui_file_dialog_display("VarsSaveDialog")) {
        if (fd->IsOk()) vars_action_save(fd->GetFilePathName().c_str());
        fd->Close();
    }
    if (ui_file_dialog_display("VarsLoadDialog")) {
        if (fd->IsOk()) {
            g_vu.pending_load_path = fd->GetFilePathName();
            g_vu.confirm_load = true;
        }
        fd->Close();
    }
    if (ui_file_dialog_display("VarsMergeDialog")) {
        if (fd->IsOk()) {
            g_vu.pending_merge_path = fd->GetFilePathName();
            g_vu.confirm_merge = true;
        }
        fd->Close();
    }
}

/**
 * @brief Vykreslí okno Variables.
 *
 * @param p_open Příznak otevření okna; křížek ho nastaví na false. NULL nebo false = nic se nekreslí.
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
void vars_window_render(bool *p_open)
{
    if (!p_open || !*p_open) return;

    const st_UI_WINDOW_SPEC spec = {_("Variables###bpt_vars_panel"), "bpt_vars_panel", VARS_WIN_W, VARS_WIN_H, VARS_WIN_MIN_W, VARS_WIN_MIN_H,
                                    ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_MenuBar, UI_WINDOW_PLACE_PORTRAIT, UI_WINDOW_KIND_TOOL};
    if (!ui_window_begin(&spec, p_open)) {
        ui_window_end();
        return;
    }
    /* okno se v minulém snímku nekreslilo: zvýraznění změn začíná bez historie */
    if (ui_change_frame_gap(&g_vu.last_frame)) g_vu.changes.clear();

    const size_t total_count = bp_vars_count();
    size_t visible_count = 0, visible_selected = 0;
    for (size_t i = 0; i < total_count; i++) {
        const bp_var_t *v = bp_vars_get_by_index(i);
        if (!v || !v->name || !vars_filter_match(v)) continue;
        visible_count++;
        if (g_vu.selected.count(v->name) > 0) visible_selected++;
    }

    /* klávesa Delete = tlačítko Delete; ne při psaní do pole a ne pod otevřeným popupem */
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && ImGui::GetActiveID() == 0 && !ImGui::GetIO().WantTextInput &&
        ImGui::IsKeyPressed(ImGuiKey_Delete, false))
        vars_request_delete_selected();

    vars_render_menubar(total_count);
    vars_render_toolbar(visible_count, total_count);
    vars_render_add_form();

    if (ImGui::BeginChild("##vars_body", ImVec2(0.0f, -ui_statusline_height()))) vars_render_body(visible_count, visible_selected, total_count);
    ImGui::EndChild();
    ui_statusline(g_vu.status, g_vu.status_error, NULL);

    vars_render_bulk_set_popup();
    vars_render_modals();
    vars_render_file_dialogs();
    ui_window_end();
}

/** @brief Přepne viditelnost okna Variables. */
void vars_window_show_hide(void)
{
    g_gui->showVarsWindow = !g_gui->showVarsWindow;
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
