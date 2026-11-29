/**
 * @file   bm_window.cpp
 * @brief  Okno "Bookmarks": pojmenované adresové záložky debuggeru.
 *
 * Rozvržení shora dolů (vzor tabulkového nástroje, ui_table_tool.h):
 * - nabídková lišta: "File" (Save, Save As..., Load..., Merge...);
 * - nástrojová lišta: Add, filtr s počtem, vpravo počet vybraných a hromadné Delete;
 * - řádek formuláře přidání (jen po stisku Add): Bookmark, Insert PC, Comment, Cancel, Add;
 * - tabulka: výběr, Own (původ příkazu), Label (tlačítko skoku do disassembleru a popisek), Address, Comment,
 *   smazání řádku; bez záložek prázdný stav;
 * - stavový řádek s výsledkem poslední souborové akce.
 *
 * Buňky Label a Comment se upravují dvojklikem: Enter a ztráta fokusu
 * zapíšou, Esc při fokusu v poli úpravu zruší. Upravuje se vstup záložky
 * (adresa nebo jméno symbolu), i když buňka Label ukazuje jméno symbolu
 * dohledané k adrese.
 *
 * Tlačítko skoku: levý klik ukáže adresu v hlavním disassembleru, pravý
 * klik otevře nabídku "Show in Disassembly" pro pět oken disassembleru.
 *
 * "Load..." nahrazuje všechny záložky a vždy se ptá; hromadné Delete se
 * ptá při více než jednom vybraném řádku; "Merge..." a křížek v řádku se
 * neptají.
 *
 * @par Vlákna
 * Jen UI vlákno. Zápisy do úložiště (bookmarks.h) kryje jeho vnitřní
 * zámek; čtení přes bookmarks_count() a bookmarks_get_by_index() zámek
 * nebere a smí jen z UI vlákna.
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
 * ---------------------------------------------------------------------------
 */

#include "main.h"
#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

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
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"

#include "bm_window.h"
#include "ui-imgui/debugger/sections/dbg_disassembled.h"
#include "ui-imgui/mcp_activity/owner_badge.h"

extern "C" {
#include "emulator/debugger/bookmarks/bookmarks.h"
#include "emulator/debugger/symbols/sym_db.h"
#include "libs/cpu-z80/z80.h"
#include "mzarch/mzarch.h"
}

/** @brief Výchozí šířka okna v logických px. */
#define BM_WIN_W 700.0f
/** @brief Výchozí výška okna v logických px. */
#define BM_WIN_H 420.0f
/** @brief Nejmenší šířka okna v logických px. */
#define BM_WIN_MIN_W 480.0f
/** @brief Nejmenší výška okna v logických px. */
#define BM_WIN_MIN_H 240.0f
/** @brief Šířka pole filtru v logických px. */
#define BM_FILTER_W 340.0f
/** @brief Výchozí šířka sloupce Address v logických px. */
#define BM_COL_ADDR_W 72.0f
/** @brief Šířka pole Bookmark ve formuláři přidání v logických px. */
#define BM_ADD_INPUT_W 140.0f
/** @brief Nejmenší šířka pole Comment ve formuláři přidání v logických px. */
#define BM_ADD_COMMENT_MIN_W 80.0f
/** @brief Počet oken disassembleru v nabídce "Show in Disassembly". */
#define BM_DISASM_SLOTS 5
/** @brief Velikost bufferu popisku záložky (jméno symbolu nebo vstup) v bajtech. */
#define BM_LABEL_MAX 128

/* ================================================================
 * Stav okna
 * ================================================================ */

namespace {

/** @brief Sloupec, jehož buňka se právě upravuje. */
enum class BmEditField { None, Label, Comment };

/**
 * @brief Stav okna Bookmarks mezi snímky.
 *
 * Invarianty: `edit_id` je 0 právě tehdy, když `edit_field` je None;
 * `selected` drží ID záložek (ID se v úložišti po smazání znovu nepřiděluje).
 */
struct BmUiState {
    char filter[128] = ""; /**< text filtru (vstup, popisek, komentář, adresa) */

    bool add_form_open = false;                       /**< formulář přidání je rozbalený */
    bool add_focus_pending = false;                   /**< po rozbalení dát fokus do pole Bookmark */
    char add_input[BOOKMARK_INPUT_MAX + 1] = "";      /**< pole Bookmark formuláře */
    char add_comment[BOOKMARK_COMMENT_MAX + 1] = "";  /**< pole Comment formuláře */
    char add_error[160] = "";                         /**< chyba formuláře (přeložená) */

    uint32_t edit_id = 0;                             /**< ID záložky s upravovanou buňkou; 0 = žádná */
    BmEditField edit_field = BmEditField::None;       /**< upravovaný sloupec */
    char edit_buffer[BOOKMARK_COMMENT_MAX + 1] = "";  /**< text upravované buňky */
    bool edit_focus_pending = false;                  /**< dát fokus do pole úpravy */
    char edit_error[160] = "";                        /**< chyba úpravy (přeložená) */

    std::set<uint32_t> selected; /**< ID vybraných záložek */

    uint32_t pending_focus_id = 0; /**< ID záložky, na kterou má tabulka odrolovat a vybrat ji; 0 = žádná */

    bool confirm_delete_selected = false; /**< modál "Delete Selected Bookmarks?" */
    bool confirm_load = false;            /**< modál "Replace All Bookmarks?" */
    std::string pending_load_path;        /**< soubor čekající na potvrzení nahrazení */

    char status[512] = "";     /**< text stavového řádku (přeložený) */
    bool status_error = false; /**< stavový řádek hlásí chybu */
};

} /* namespace */

/** @brief Stav okna. */
static BmUiState g_bm;

/**
 * @brief Nastaví text stavového řádku.
 * @param error true = hláška je chyba (kreslí se červeně).
 * @param fmt   Formát printf (přeložený).
 */
static void bm_status(bool error, const char *fmt, ...) G_GNUC_PRINTF(2, 3);
static void bm_status(bool error, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_bm.status, sizeof(g_bm.status), fmt, ap);
    va_end(ap);
    g_bm.status_error = error;
}

/**
 * @brief Určí popisek záložky pro sloupec Label.
 *
 * Když vstup jde převést na adresu, pro tu adresu existuje symbol a vstup
 * není přímo jeho jméno (je to tedy zápis adresy), je popiskem jméno
 * symbolu; jinak vstup sám.
 *
 * @param user_input Vstup záložky; NULL nebo prázdný = prázdný popisek.
 * @param out        Výstupní buffer.
 * @param outsize    Velikost bufferu v bajtech.
 */
static void bm_compute_label(const char *user_input, char *out, size_t outsize)
{
    if (!out || outsize == 0) return;
    out[0] = '\0';
    if (!user_input || !user_input[0]) return;
    uint16_t addr = 0;
    if (bookmarks_resolve_addr(user_input, &addr)) {
        const st_SYMBOL *sym = sym_db_lookup_by_addr(addr, 0);
        if (sym && sym->name && sym->name[0] && strcmp(user_input, sym->name) != 0) {
            snprintf(out, outsize, "%s", sym->name);
            return;
        }
    }
    snprintf(out, outsize, "%s", user_input);
}

/**
 * @brief Projde záložka filtrem?
 *
 * Text filtru se hledá bez ohledu na velikost písmen ve vstupu záložky,
 * v popisku (bm_compute_label()), v komentáři a v adrese zapsané čtyřmi
 * hex číslicemi (jak ji ukazuje sloupec Address).
 *
 * @param bm Záznam záložky; NULL nebo záznam bez vstupu = neprojde.
 * @return true = záložka se má zobrazit (prázdný filtr propustí vše).
 */
static bool bm_filter_match(const bookmark_t *bm)
{
    if (!bm || !bm->user_input) return false;
    if (!g_bm.filter[0]) return true;
    if (ui_filter_match(g_bm.filter, bm->user_input)) return true;
    char label[BM_LABEL_MAX];
    bm_compute_label(bm->user_input, label, sizeof(label));
    if (ui_filter_match(g_bm.filter, label)) return true;
    if (bm->comment && ui_filter_match(g_bm.filter, bm->comment)) return true;
    uint16_t addr = 0;
    if (bookmarks_resolve_addr(bm->user_input, &addr)) {
        char hex[8];
        snprintf(hex, sizeof(hex), "%04X", (unsigned)addr);
        if (ui_filter_match(g_bm.filter, hex)) return true;
    }
    return false;
}

/** @brief Ukončí úpravu buňky bez zápisu. */
static void bm_cancel_edit(void)
{
    g_bm.edit_id = 0;
    g_bm.edit_field = BmEditField::None;
    g_bm.edit_buffer[0] = '\0';
    g_bm.edit_error[0] = '\0';
}

/** @brief Zapomene výběr a úpravu (po nahrazení záložek ze souboru). */
static void bm_forget_rows(void)
{
    g_bm.selected.clear();
    bm_cancel_edit();
}

/** @brief Vyřadí z výběru ID záložek, které už v úložišti nejsou (smazal je někdo jiný než okno). */
static void bm_prune_selection(void)
{
    for (auto it = g_bm.selected.begin(); it != g_bm.selected.end();) {
        if (bookmarks_get_by_id(*it)) ++it;
        else it = g_bm.selected.erase(it);
    }
}

/** @brief Vyprázdní pole formuláře přidání. */
static void bm_add_form_reset(void)
{
    g_bm.add_input[0] = '\0';
    g_bm.add_comment[0] = '\0';
    g_bm.add_error[0] = '\0';
}

/** @brief Rozbalí formulář přidání a dá fokus do pole Bookmark. */
static void bm_add_form_open(void)
{
    g_bm.add_form_open = true;
    g_bm.add_focus_pending = true;
}

/** @brief Sbalí formulář přidání a zahodí rozepsané hodnoty. */
static void bm_add_form_close(void)
{
    bm_add_form_reset();
    g_bm.add_form_open = false;
}

/**
 * @brief Založí záložku z formuláře přidání.
 *
 * Při prázdném vstupu nebo když úložiště záložku nezaloží, nastaví chybu
 * formuláře a pole nechá být.
 *
 * @return true = záložka byla založena a formulář vyprázdněn.
 */
static bool bm_add_form_submit(void)
{
    g_bm.add_error[0] = '\0';
    if (!g_bm.add_input[0]) {
        snprintf(g_bm.add_error, sizeof(g_bm.add_error), "%s", _("Address or symbol required"));
        return false;
    }
    if (bookmarks_add(g_bm.add_input, g_bm.add_comment) == 0) {
        snprintf(g_bm.add_error, sizeof(g_bm.add_error), "%s", _("Could not add the bookmark."));
        return false;
    }
    bm_add_form_reset();
    return true;
}

/**
 * @brief Začne úpravu buňky.
 * @param id      ID záložky.
 * @param field   Upravovaný sloupec (Label nebo Comment).
 * @param initial Výchozí text pole (vstup záložky, nebo komentář); NULL = prázdný.
 */
static void bm_begin_edit(uint32_t id, BmEditField field, const char *initial)
{
    g_bm.edit_id = id;
    g_bm.edit_field = field;
    g_bm.edit_focus_pending = true;
    g_bm.edit_error[0] = '\0';
    snprintf(g_bm.edit_buffer, sizeof(g_bm.edit_buffer), "%s", initial ? initial : "");
}

/**
 * @brief Zapíše upravovanou buňku do úložiště.
 *
 * Nezměněný text se nezapisuje. Záložka, která mezitím zanikla, úpravu
 * ukončí bez zápisu.
 *
 * @return true = zapsáno (nebo nebylo co zapsat) a úprava skončila;
 *         false = neplatný vstup, úprava pokračuje a edit_error nese důvod.
 */
static bool bm_apply_edit(void)
{
    if (g_bm.edit_id == 0) return true;
    const bookmark_t *bm = bookmarks_get_by_id(g_bm.edit_id);
    if (!bm) {
        bm_cancel_edit();
        return true;
    }
    if (g_bm.edit_field == BmEditField::Label) {
        if (!g_bm.edit_buffer[0]) {
            snprintf(g_bm.edit_error, sizeof(g_bm.edit_error), "%s", _("Address or symbol required"));
            return false;
        }
        if (strcmp(g_bm.edit_buffer, bm->user_input ? bm->user_input : "") != 0 && !bookmarks_set_user_input(g_bm.edit_id, g_bm.edit_buffer)) {
            snprintf(g_bm.edit_error, sizeof(g_bm.edit_error), "%s", _("Could not change the bookmark."));
            return false;
        }
    } else if (g_bm.edit_field == BmEditField::Comment) {
        if (strcmp(g_bm.edit_buffer, bm->comment ? bm->comment : "") != 0) bookmarks_set_comment(g_bm.edit_id, g_bm.edit_buffer);
    }
    bm_cancel_edit();
    return true;
}

/* ================================================================
 * Akce
 * ================================================================ */

/**
 * @brief Otevře souborový dialog okna ve složce výchozího souboru záložek.
 * @param key       Klíč dialogu (BookmarksSaveDialog, BookmarksLoadDialog, BookmarksMergeDialog).
 * @param title     Přeložený titulek.
 * @param filters   Filtr přípon.
 * @param overwrite true = dialog ukládání (s dotazem na přepsání).
 */
static void bm_open_file_dialog(const char *key, const char *title, const char *filters, bool overwrite)
{
    IGFD::FileDialogConfig config;
    const char *def = bookmarks_default_filepath();
    config.path = def ? def : ".";
    config.countSelectionMax = 1;
    config.flags = ImGuiFileDialogFlags_Modal | ImGuiFileDialogFlags_DontShowHiddenFiles;
    if (overwrite) config.flags |= ImGuiFileDialogFlags_ConfirmOverwrite;
    imgui_filechooser_prepare_config(BASEUI_FCHOOSER_CAT_DBG_LISTS, config);
    ImGuiFileDialog::Instance()->OpenDialog(key, title, filters, config);
}

/**
 * @brief Uloží záložky do souboru a výsledek napíše do stavového řádku.
 * @param path Cesta; NULL = výchozí soubor podle stroje.
 */
static void bm_action_save(const char *path)
{
    if (bookmarks_save(path)) {
        const char *def = path ? NULL : bookmarks_default_filepath();
        bm_status(false, _("Saved to %s"), path ? path : (def ? def : _("(default)")));
    } else {
        bm_status(true, "%s", _("Save failed (I/O error)"));
    }
}

/**
 * @brief Nahradí záložky obsahem souboru a výsledek napíše do stavového řádku.
 * @param path Cesta k souboru.
 * @post Výběr a rozdělaná úprava buňky jsou zapomenuty.
 */
static void bm_action_load(const char *path)
{
    if (bookmarks_load(path)) bm_status(false, _("Loaded from %s"), path);
    else bm_status(true, "%s", _("Load failed (parse/I/O error)"));
    bm_forget_rows();
}

/**
 * @brief Přidá záložky ze souboru k dosavadním a výsledek napíše do stavového řádku.
 * @param path Cesta k souboru.
 */
static void bm_action_merge(const char *path)
{
    if (bookmarks_merge(path)) bm_status(false, _("Merged from %s"), path);
    else bm_status(true, "%s", _("Merge failed (parse/I/O error)"));
}

/**
 * @brief Smaže jednu záložku a uklidí po ní stav okna.
 * @param id ID záložky.
 */
static void bm_delete_one(uint32_t id)
{
    g_bm.selected.erase(id);
    if (g_bm.edit_id == id) bm_cancel_edit();
    bookmarks_remove(id);
}

/** @brief Smaže všechny vybrané záložky. */
static void bm_delete_selected(void)
{
    const std::vector<uint32_t> to_del(g_bm.selected.begin(), g_bm.selected.end());
    for (const uint32_t id : to_del) bm_delete_one(id);
    g_bm.selected.clear();
}

/** @brief Požadavek na smazání vybraných: jeden řádek hned, víc řádků s dotazem. */
static void bm_request_delete_selected(void)
{
    if (g_bm.selected.empty()) return;
    if (g_bm.selected.size() > 1) g_bm.confirm_delete_selected = true;
    else bm_delete_selected();
}

/* ================================================================
 * Veřejné funkce
 * ================================================================ */

/**
 * @brief Otevře okno Bookmarks, rozbalí formulář přidání a dá fokus do pole Bookmark.
 * @pre UI vlákno.
 */
void bm_window_open_with_focus_to_input(void)
{
    g_gui->showBookmarksWindow = true;
    bm_add_form_open();
}

/**
 * @brief Otevře okno Bookmarks a požádá o odrolování na záložku a její výběr.
 *
 * Požadavek vyřídí nejbližší kreslení tabulky; záložka, která neexistuje
 * nebo ji skrývá filtr, požadavek tiše zahodí.
 *
 * @param bm_id ID záložky; 0 = nic se nestane (ani okno se neotevře).
 * @pre UI vlákno.
 */
void bm_window_focus_id(uint32_t bm_id)
{
    if (bm_id == 0) return;
    g_gui->showBookmarksWindow = true;
    g_bm.pending_focus_id = bm_id;
}

/* ================================================================
 * Části okna
 * ================================================================ */

/** @brief Nabídková lišta okna: "File". */
static void bm_render_menubar(void)
{
    if (!ui_tool_menubar_begin()) return;
    if (ImGui::BeginMenu(_L("File##bm_menu_file"))) {
        if (ImGui::MenuItem(_L("Save##bm_save"))) bm_action_save(NULL);
        ui_tooltip(_("Save to default per-arch .bookmarks file"));
        if (ImGui::MenuItem(_L("Save As...##bm_saveas"))) bm_open_file_dialog("BookmarksSaveDialog", _("Save Bookmarks As..."), ".bookmarks", true);
        ui_tooltip(_("Save bookmarks to a chosen file."));
        if (ImGui::MenuItem(_L("Load...##bm_load"))) bm_open_file_dialog("BookmarksLoadDialog", _("Load Bookmarks From..."), ".bookmarks,.*", false);
        ui_tooltip(_("Replace current bookmarks with file content"));
        if (ImGui::MenuItem(_L("Merge...##bm_merge"))) bm_open_file_dialog("BookmarksMergeDialog", _("Merge Bookmarks From..."), ".bookmarks,.*", false);
        ui_tooltip(_("Add bookmarks from file (skip identical duplicates)"));
        ImGui::EndMenu();
    }
    ui_tool_menubar_end();
}

/**
 * @brief Nástrojová lišta: Add, filtr, vpravo počet vybraných a hromadné Delete.
 * @param visible_count Počet záložek, které prošly filtrem.
 * @param total_count   Počet všech záložek.
 */
static void bm_render_toolbar(size_t visible_count, size_t total_count)
{
    ui_toolbar_begin("bm_toolbar");
    if (ui_toolbar_button(_L("Add##bm_add_toggle"), ICON_LC_PLUS, true, _("Add a new bookmark (expands form below)."))) {
        if (g_bm.add_form_open) bm_add_form_close();
        else bm_add_form_open();
    }
    ui_filter_field("bm_filter", g_bm.filter, sizeof(g_bm.filter), _("Filter by label, comment or address"), visible_count, total_count, BM_FILTER_W);
    ui_tooltip(_("Filter matches label, comment, or address (case-insensitive substring)."));

    ui_toolbar_right();
    char sel[64];
    snprintf(sel, sizeof(sel), _("%zu selected"), g_bm.selected.size());
    ui_toolbar_text(sel);
    if (ui_toolbar_button(_L("Delete##bm_bulk_del"), ICON_LC_TRASH_2, !g_bm.selected.empty(),
                          _("Delete selected bookmarks (asks first when more than one).")))
        bm_request_delete_selected();
    ui_toolbar_end();
}

/**
 * @brief Řádek formuláře přidání pod lištou: Bookmark, Insert PC, Comment, Cancel a Add.
 *
 * Enter v kterémkoli poli přidá, Esc (fokus ve formuláři) formulář zavře.
 * Tlačítko Add je při prázdném poli Bookmark zakázané. Když přidání
 * selže, formulář zůstane otevřený a chyba se píše červeně pod řádek.
 */
static void bm_render_add_form(void)
{
    if (!g_bm.add_form_open) return;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, UI_COL_CARD);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui_px(UI_ROW_GAP), ui_px(UI_ROW_GAP)));
    if (ImGui::BeginChild("##bm_add_form", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding)) {
        ui_layout_push();
        ImGui::PushStyleColor(ImGuiCol_FrameBg, UI_COL_PANEL);
        const float gap = ui_px(UI_ROW_GAP);
        const char *cancel_lbl = _L("Cancel##bm_add_cancel");
        const char *add_lbl = _L("Add##bm_add_btn");
        const float buttons_w = ui_button_icon_fit_width(cancel_lbl, NULL) + gap + ui_button_icon_fit_width(add_lbl, NULL);
        bool submit = false;

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(_("Bookmark"));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ui_px(BM_ADD_INPUT_W));
        if (g_bm.add_focus_pending) {
            ImGui::SetKeyboardFocusHere();
            g_bm.add_focus_pending = false;
        }
        {
            UiMonoFontScope mono;
            if (ImGui::InputTextWithHint("##bm_add_input", _("address or symbol"), g_bm.add_input, sizeof(g_bm.add_input), ImGuiInputTextFlags_EnterReturnsTrue))
                submit = true;
        }
        ImGui::SameLine();
        if (ui_button(_L("Insert PC##bm_add_pc"), UI_BUTTON_DEFAULT) && g_mzarch_main.cpu) {
            snprintf(g_bm.add_input, sizeof(g_bm.add_input), "#%04X", (unsigned)g_mzarch_main.cpu->pc);
            g_bm.add_error[0] = '\0';
        }
        ui_tooltip(_("Insert current PC as #XXXX"));
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(_("Comment"));
        ImGui::SameLine();
        float comment_w = ImGui::GetContentRegionAvail().x - buttons_w - gap;
        if (comment_w < ui_px(BM_ADD_COMMENT_MIN_W)) comment_w = ui_px(BM_ADD_COMMENT_MIN_W);
        ImGui::SetNextItemWidth(comment_w);
        if (ImGui::InputText("##bm_add_comment", g_bm.add_comment, sizeof(g_bm.add_comment), ImGuiInputTextFlags_EnterReturnsTrue)) submit = true;
        ImGui::SameLine();
        const bool cancel = ui_button(cancel_lbl, UI_BUTTON_DEFAULT);
        ImGui::SameLine();
        /* stav pole se čte až tady: Insert PC ho v tomto snímku mohlo naplnit */
        ImGui::BeginDisabled(g_bm.add_input[0] == '\0');
        if (ui_button(add_lbl, UI_BUTTON_PRIMARY)) submit = true;
        ImGui::EndDisabled();

        if (g_bm.add_error[0]) {
            ImGui::PushFont(NULL, UI_FONT_SMALL);
            ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_RED_TEXT);
            ImGui::TextWrapped("%s", g_bm.add_error);
            ImGui::PopStyleColor();
            ImGui::PopFont();
        }
        ImGui::PopStyleColor();
        ui_layout_pop();

        /* bez hierarchie popupů: Esc v dotazu nebo roletě nad oknem patří jim, formulář nezavírá */
        const bool esc = ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows | ImGuiFocusedFlags_NoPopupHierarchy) && ImGui::IsKeyPressed(ImGuiKey_Escape, false);
        if (submit) {
            if (bm_add_form_submit()) g_bm.add_form_open = false;
            else g_bm.add_focus_pending = true;
        } else if (cancel || esc) {
            bm_add_form_close();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

/**
 * @brief Pole úpravy buňky přes šířku buňky; Enter a ztráta fokusu zapíšou, Esc při fokusu v poli úpravu zruší.
 *
 * Chyba zápisu se píše červeně pod pole a úprava pokračuje.
 *
 * @param mono     true = neproporcionálním písmem.
 * @param buf_size Největší délka textu včetně ukončovací nuly (nejvýš velikost edit_buffer).
 */
static void bm_render_edit_field(bool mono, size_t buf_size)
{
    if (buf_size > sizeof(g_bm.edit_buffer)) buf_size = sizeof(g_bm.edit_buffer);
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (g_bm.edit_focus_pending) {
        ImGui::SetKeyboardFocusHere();
        g_bm.edit_focus_pending = false;
    }
    ImFont *font = mono ? ui_font_mono() : NULL;
    if (font) ImGui::PushFont(font, 0.0f);
    const bool enter = ImGui::InputText("##bm_edit", g_bm.edit_buffer, buf_size, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    if (font) ImGui::PopFont();
    const bool deactivated = ImGui::IsItemDeactivated();
    if (enter) {
        if (!bm_apply_edit()) g_bm.edit_focus_pending = true;
    } else if (deactivated) {
        /* pole ztratilo fokus: Esc (zpracoval ho InputText tohoto pole) ruší, cokoli jiného zapisuje */
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) bm_cancel_edit();
        else if (!bm_apply_edit()) g_bm.edit_focus_pending = true;
    }
    if (g_bm.edit_error[0]) {
        ImGui::PushFont(NULL, UI_FONT_SMALL);
        ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_RED_TEXT);
        ImGui::TextWrapped("%s", g_bm.edit_error);
        ImGui::PopStyleColor();
        ImGui::PopFont();
    }
}

/**
 * @brief Tlačítko skoku do disassembleru a jeho nabídka "Show in Disassembly".
 *
 * Levý klik ukáže adresu v hlavním disassembleru, pravý klik otevře
 * nabídku s pěti okny disassembleru. U nerozluštitelné adresy je tlačítko
 * zakázané (bez bubliny a bez nabídky).
 *
 * @param addr_valid true = adresu záložky se podařilo určit.
 * @param addr       Adresa záložky (platná jen při addr_valid).
 * @pre Uvnitř buňky tabulky nástroje, na zásobníku ID řádku.
 * @post Poslední položkou ImGui je tlačítko; další prvek lze připojit přes ImGui::SameLine().
 */
static void bm_render_jump_button(bool addr_valid, uint16_t addr)
{
    ImGui::BeginDisabled(!addr_valid);
    if (ui_tool_icon_button("##bm_focus_btn", ICON_LC_ARROW_RIGHT, ">", _("Focus in primary disassembly. Right-click for additional actions.")))
        dbg_disasm_show_in_slot(0, addr);
    const bool open_popup = addr_valid && ImGui::IsItemClicked(ImGuiMouseButton_Right);
    ImGui::EndDisabled();
    if (open_popup) ImGui::OpenPopup("bm_show_in_popup");
    if (ImGui::BeginPopup("bm_show_in_popup")) {
        for (int slot = 0; slot < BM_DISASM_SLOTS; slot++) {
            char label[160];
            if (slot == 0) snprintf(label, sizeof(label), "%s##bm_show_in_%d", _("Show in Disassembly (main)"), slot);
            else snprintf(label, sizeof(label), "%s #%d##bm_show_in_%d", _("Show in Disassembly"), slot + 1, slot);
            if (ImGui::MenuItem(label)) dbg_disasm_show_in_slot(slot, addr);
        }
        ImGui::EndPopup();
    }
}

/**
 * @brief Vykreslí řádek tabulky pro jednu záložku.
 * @param bm             Záznam záložky (prošel filtrem); platí jen do prvního zápisu do úložiště.
 * @param pending_delete Výstup: ID záložky, u které uživatel stiskl křížek (jinak se nemění).
 * @pre Uvnitř otevřené tabulky nástroje; @p bm a @p pending_delete nejsou NULL.
 */
static void bm_render_row(const bookmark_t *bm, uint32_t *pending_delete)
{
    /* kopie: zápis do úložiště během řádku může záznamy přesunout nebo uvolnit */
    const uint32_t row_id = bm->id;
    const std::string row_input = bm->user_input ? bm->user_input : "";
    const std::string row_comment = bm->comment ? bm->comment : "";
    const en_DBGAPI_CMD_ORIGIN row_origin = bm->cmd_origin;
    uint16_t addr = 0;
    const bool addr_valid = bookmarks_resolve_addr(row_input.c_str(), &addr);
    char label[BM_LABEL_MAX];
    bm_compute_label(row_input.c_str(), label, sizeof(label));
    bool selected = g_bm.selected.count(row_id) > 0;
    const bool editing = (g_bm.edit_id == row_id);
    bool dbl = false;

    ImGui::PushID((int)row_id);
    ui_tool_table_row(selected);

    if (ui_checkbox("##bm_sel", &selected)) {
        if (selected) g_bm.selected.insert(row_id);
        else g_bm.selected.erase(row_id);
    }

    ImGui::TableSetColumnIndex(1);
    owner_badge_render_cell(row_origin);

    ImGui::TableSetColumnIndex(2);
    if (editing && g_bm.edit_field == BmEditField::Label) {
        bm_render_edit_field(true, BOOKMARK_INPUT_MAX + 1);
    } else {
        bm_render_jump_button(addr_valid, addr);
        ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP * 0.5f));
        ui_tool_cell_text("##label", label, addr_valid ? UI_COL_TEXT : UI_COL_TEXT_DISABLED, false, false, &dbl);
        if (addr_valid) {
            ui_tooltip(_("Double-click to edit the address or symbol."));
        } else {
            char tip[512];
            snprintf(tip, sizeof(tip), "%s\n%s", _("Cannot resolve address (symbol not found and not a hex literal)"),
                     _("Double-click to edit the address or symbol."));
            ui_tooltip(tip);
        }
        if (dbl) bm_begin_edit(row_id, BmEditField::Label, row_input.c_str());
    }

    ImGui::TableSetColumnIndex(3);
    if (addr_valid) ui_tool_cell_hex("##addr", addr, 4, NULL);
    else ui_tool_cell_text("##addr", "----", UI_COL_TEXT_SECONDARY, true, false, NULL);

    ImGui::TableSetColumnIndex(4);
    if (editing && g_bm.edit_field == BmEditField::Comment) {
        bm_render_edit_field(false, BOOKMARK_COMMENT_MAX + 1);
    } else {
        const bool none = row_comment.empty();
        ui_tool_cell_text("##comment", none ? _("(no comment)") : row_comment.c_str(), none ? UI_COL_TEXT_SECONDARY : UI_COL_TEXT, false, false, &dbl);
        ui_tooltip(_("Double-click to edit comment (free text, max 256 chars)."));
        if (dbl) bm_begin_edit(row_id, BmEditField::Comment, row_comment.c_str());
    }

    ImGui::TableSetColumnIndex(5);
    if (ui_tool_icon_button("##bm_del", ICON_LC_X, "x", _("Remove this bookmark."))) *pending_delete = row_id;

    ImGui::PopID();
}

/**
 * @brief Tabulka záložek, nebo prázdný stav.
 *
 * Vyřídí i požadavek bm_window_focus_id(): odroluje na řádek a vybere
 * jen jeho. Požadavek na záložku, která se nekreslí, se zahodí.
 *
 * @param visible_count    Počet záložek, které prošly filtrem.
 * @param visible_selected Počet vybraných mezi nimi.
 * @param total_count      Počet všech záložek.
 */
static void bm_render_body(size_t visible_count, size_t visible_selected, size_t total_count)
{
    uint32_t focus_id = g_bm.pending_focus_id;
    g_bm.pending_focus_id = 0;

    if (total_count == 0) {
        if (ui_empty_state(ICON_LC_BOOKMARK, _("No bookmarks yet"), _("Add one here, or from the disassembly with a right-click."),
                           _L("Add Bookmark##bm_empty_add")))
            bm_add_form_open();
        return;
    }
    if (visible_count == 0) {
        if (ui_empty_state_ex(ICON_LC_SEARCH, _("No rows match the filter."), NULL, _L("Clear Filter##bm_empty_clear"), NULL)) g_bm.filter[0] = '\0';
        /* upravovaný řádek skryl filtr: úpravu zahodit */
        if (g_bm.edit_id != 0) bm_cancel_edit();
        return;
    }
    if (!ui_tool_table_begin("###bm_table", 6, ImGuiTableFlags_NoSavedSettings)) return;
    const float box_w = ui_px(UI_CHECKBOX_SIZE);
    ImGui::TableSetupColumn("##sel", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoResize, box_w);
    /* sloupec Own je široký jako jeho záhlaví (verzálkami, malým písmem) */
    const char *own_lbl = _L("Own##bm_col_owner");
    char own_shown[64], own_upper[64];
    snprintf(own_shown, sizeof(own_shown), "%.*s", (int)(ImGui::FindRenderedTextEnd(own_lbl) - own_lbl), own_lbl);
    ui_text_upper(own_upper, sizeof(own_upper), own_shown);
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    const float own_w = ImMax(ceilf(ImGui::CalcTextSize(own_upper).x), box_w);
    ImGui::PopFont();
    ImGui::TableSetupColumn(own_lbl, ImGuiTableColumnFlags_WidthFixed, own_w);
    ImGui::TableSetupColumn(_("Label"), ImGuiTableColumnFlags_WidthStretch, 3.0f);
    ImGui::TableSetupColumn(_("Address"), ImGuiTableColumnFlags_WidthFixed, ui_px(BM_COL_ADDR_W));
    ImGui::TableSetupColumn(_("Comment"), ImGuiTableColumnFlags_WidthStretch, 4.0f);
    ImGui::TableSetupColumn("##del", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoResize, ui_px(UI_CONTROL_H));
    ui_tool_table_headers();
    ImGui::TableSetColumnIndex(0);
    const int sel_all = ui_select_all_header("##bm_selall", visible_selected, visible_count);
    if (sel_all >= 0) {
        /* jen zobrazené řádky (jako dřív): výběr skrytých filtrem se nemění */
        for (size_t i = 0; i < total_count; i++) {
            const bookmark_t *bm = bookmarks_get_by_index(i);
            if (!bm_filter_match(bm)) continue;
            if (sel_all) g_bm.selected.insert(bm->id);
            else g_bm.selected.erase(bm->id);
        }
    }

    uint32_t pending_delete = 0;
    /* úprava rozdělaná už před tímto snímkem (úprava započatá dvojklikem v tomto snímku se neposuzuje) */
    const uint32_t edit_before = g_bm.edit_id;
    bool edit_seen = false;
    for (size_t i = 0; i < total_count; i++) {
        const bookmark_t *bm = bookmarks_get_by_index(i);
        if (!bm_filter_match(bm)) continue;
        const uint32_t row_id = bm->id;
        if (edit_before == row_id) edit_seen = true;
        bm_render_row(bm, &pending_delete);
        if (focus_id != 0 && row_id == focus_id) {
            ImGui::SetScrollHereY(0.5f);
            g_bm.selected.clear();
            g_bm.selected.insert(focus_id);
            focus_id = 0;
        }
        if (pending_delete != 0) {
            /* úložiště se smazáním posune: zbytek řádků až v příštím snímku */
            bm_delete_one(pending_delete);
            edit_seen = true;
            break;
        }
    }
    /* upravovaný řádek zmizel (smazal ho někdo jiný nebo ho skryl filtr): úpravu zahodit */
    if (!edit_seen && edit_before != 0 && g_bm.edit_id == edit_before) bm_cancel_edit();
    ui_tool_table_end();
}

/** @brief Potvrzovací modály okna (smazání vybraných, nahrazení ze souboru). */
static void bm_render_modals(void)
{
    char text[1024];

    snprintf(text, sizeof(text), _("Delete %zu selected bookmark(s)?"), g_bm.selected.size());
    if (ui_confirm_modal("bm_confirm_delsel", &g_bm.confirm_delete_selected, _("Delete Selected Bookmarks?"), text, _L("Delete##bm_confirm_delsel_yes"),
                         true) == 1)
        bm_delete_selected();

    char head[256];
    snprintf(head, sizeof(head), _("Replace current %zu bookmarks with content of:"), bookmarks_count());
    snprintf(text, sizeof(text), "%s\n%s", head, g_bm.pending_load_path.c_str());
    const int load = ui_confirm_modal("bm_confirm_load", &g_bm.confirm_load, _("Replace All Bookmarks?"), text, _L("Replace##bm_confirm_load_yes"), true);
    if (load == 1) bm_action_load(g_bm.pending_load_path.c_str());
    if (load >= 0) g_bm.pending_load_path.clear();
}

/** @brief Souborové dialogy okna: uložení a sloučení hned, nahrazení až po potvrzení v modálu. */
static void bm_render_file_dialogs(void)
{
    ImGuiFileDialog *fd = ImGuiFileDialog::Instance();
    if (ui_file_dialog_display("BookmarksSaveDialog")) {
        if (fd->IsOk()) bm_action_save(fd->GetFilePathName().c_str());
        fd->Close();
    }
    if (ui_file_dialog_display("BookmarksLoadDialog")) {
        if (fd->IsOk()) {
            g_bm.pending_load_path = fd->GetFilePathName();
            g_bm.confirm_load = true;
        }
        fd->Close();
    }
    if (ui_file_dialog_display("BookmarksMergeDialog")) {
        if (fd->IsOk()) bm_action_merge(fd->GetFilePathName().c_str());
        fd->Close();
    }
}

/**
 * @brief Vykreslí okno Bookmarks.
 *
 * @param p_open Příznak otevření okna; křížek ho nastaví na false. NULL nebo false = nic se nekreslí.
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
void bm_window_render(bool *p_open)
{
    if (!p_open || !*p_open) return;

    const st_UI_WINDOW_SPEC spec = {_("Bookmarks###bm_window"), "bm_window", BM_WIN_W, BM_WIN_H, BM_WIN_MIN_W, BM_WIN_MIN_H,
                                    ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_MenuBar, UI_WINDOW_PLACE_PORTRAIT, UI_WINDOW_KIND_TOOL};
    if (!ui_window_begin(&spec, p_open)) {
        ui_window_end();
        return;
    }

    bm_prune_selection();
    const size_t total_count = bookmarks_count();
    size_t visible_count = 0, visible_selected = 0;
    for (size_t i = 0; i < total_count; i++) {
        const bookmark_t *bm = bookmarks_get_by_index(i);
        if (!bm_filter_match(bm)) continue;
        visible_count++;
        if (g_bm.selected.count(bm->id) > 0) visible_selected++;
    }

    /* klávesa Delete = tlačítko Delete; ne při psaní do pole a ne pod otevřeným popupem */
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && ImGui::GetActiveID() == 0 && !ImGui::GetIO().WantTextInput &&
        ImGui::IsKeyPressed(ImGuiKey_Delete, false))
        bm_request_delete_selected();

    bm_render_menubar();
    bm_render_toolbar(visible_count, total_count);
    bm_render_add_form();

    if (ImGui::BeginChild("##bm_body", ImVec2(0.0f, -ui_statusline_height()))) bm_render_body(visible_count, visible_selected, total_count);
    ImGui::EndChild();
    ui_statusline(g_bm.status, g_bm.status_error, NULL);

    bm_render_modals();
    bm_render_file_dialogs();
    ui_window_end();
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
