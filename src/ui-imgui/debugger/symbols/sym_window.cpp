/**
 * @file   sym_window.cpp
 * @brief  Okno "Symbols": prohlížeč a editor databáze symbolů debuggeru (sym_db.h).
 *
 * Rozvržení shora dolů (vzor tabulkového nástroje, ui_table_tool.h):
 * - nabídková lišta: "File" (Load..., Save .lbl As..., Auto Load on Start, Auto Save on Exit, Default File...,
 *   Load Default Now, Save Default Now, Clear All...);
 * - nástrojová lišta: Add, filtr s počtem, vpravo počet vybraných a Delete;
 * - řádek formuláře přidání (jen po stisku Add);
 * - tělo: vlevo seznam skupin podle zdroje symbolu (All, LBL, MAP, NOI, SYM), vpravo tabulka: výběr, Own, Name,
 *   Address, Bank, Source, Comment, smazání řádku; bez symbolů prázdný stav;
 * - stavový řádek s výsledkem poslední akce (chyba úpravy buňky a chyba souboru červeně).
 *
 * Tabulka se kreslí přes ImGuiListClipper nad seznamem indexů řádků, které
 * prošly filtrem (text a skupina). Seznam, počty skupin a počet vybraných
 * mezi zobrazenými se přepočítávají jen při změně verze databáze
 * (sym_db_get_version()), filtru, skupiny nebo výběru, ne každý snímek.
 *
 * Mazání (křížek, Delete, Clear All...) maže symboly všech zdrojů, tedy
 * i importované ze souborů .noi, .map a .sym.
 *
 * @par Vlákna
 * Jen UI vlákno. Databázi symbolů čte a mění jen UI vlákno (sym_db.h).
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3), viz hlavička v breakpoints.h.
 */

#include "main.h"
#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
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
#include "ui-imgui/mcp_activity/owner_badge.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"

#include "sym_window.h"

extern "C" {
#include "emulator/debugger/symbols/sym_db.h"
}

/** @brief Výchozí šířka okna v logických px. */
#define SYM_WIN_W 860.0f
/** @brief Výchozí výška okna v logických px. */
#define SYM_WIN_H 500.0f
/** @brief Nejmenší šířka okna v logických px. */
#define SYM_WIN_MIN_W 520.0f
/** @brief Nejmenší výška okna v logických px. */
#define SYM_WIN_MIN_H 260.0f
/** @brief Šířka pole filtru v logických px. */
#define SYM_FILTER_W 360.0f
/** @brief Šířka seznamu skupin v logických px. */
#define SYM_GROUPS_W 150.0f
/** @brief Výchozí šířka sloupce Name v logických px. */
#define SYM_COL_NAME_W 180.0f
/** @brief Nejmenší šířka sloupce Own v logických px. */
#define SYM_COL_OWN_MIN_W 24.0f
/** @brief Nejmenší šířka sloupce Bank v logických px. */
#define SYM_COL_BANK_MIN_W 32.0f
/** @brief Nejmenší šířka sloupce Source v logických px. */
#define SYM_COL_SOURCE_MIN_W 36.0f
/** @brief Šířka pole Name ve formuláři přidání v logických px. */
#define SYM_ADD_NAME_W 160.0f
/** @brief Nejmenší šířka pole Comment ve formuláři přidání v logických px. */
#define SYM_ADD_COMMENT_MIN_W 80.0f
/** @brief Největší šířka cesty výchozího souboru v nabídce File v logických px. */
#define SYM_MENU_PATH_W 320.0f
/** @brief Největší délka jména symbolu, kterou okno přijme (znaky). */
#define SYM_NAME_MAX 63

/* ================================================================
 * Stav okna
 * ================================================================ */

namespace {

/** @brief Sloupec, jehož buňka se právě upravuje. */
enum class SymEditField { None, Name, Addr, Comment };

/** @brief Skupina levého panelu "Source"; hodnota je zároveň index řádku v ui_group_list(). */
enum SymGroup {
    SYM_GROUP_ALL = 0, /**< všechny symboly */
    SYM_GROUP_LBL,     /**< zdroj SYM_SOURCE_LBL (uživatelské a upravené symboly) */
    SYM_GROUP_MAP,     /**< zdroj SYM_SOURCE_MAP (linker map) */
    SYM_GROUP_NOI,     /**< zdroj SYM_SOURCE_NOI (NoICE) */
    SYM_GROUP_SYM,     /**< zdroj SYM_SOURCE_SJASMPLUS (soubor .sym) */
    SYM_GROUP_OTHER,   /**< neznámý zdroj ("??"); řádek se ukazuje, jen když takové symboly existují */
    SYM_GROUP_COUNT    /**< počet skupin */
};

/**
 * @brief Stav okna Symbols mezi snímky.
 *
 * Invarianty: `editing_name` je prázdné právě tehdy, když `editing_field`
 * je None; `selected` drží jména symbolů (po přepočtu jen těch, které
 * v databázi existují). Pole `shown`, `shown_selected`, `group_counts`
 * a `edit_row` jsou mezipaměť platná, dokud `cache_valid` a klíče
 * `cache_*` odpovídají databázi a filtru (sym_cache_refresh()).
 */
struct SymUiState {
    char filter[128] = "";     /**< text filtru (jméno, komentář, adresa) */
    int group = SYM_GROUP_ALL; /**< vybraná skupina levého panelu (SymGroup) */

    bool add_form_open = false;     /**< formulář přidání je rozbalený */
    bool add_focus_pending = false; /**< po rozbalení dát fokus do pole Address */
    char add_addr[16] = "";         /**< pole Address formuláře */
    char add_name[64] = "";         /**< pole Name formuláře */
    char add_comment[256] = "";     /**< pole Comment formuláře */
    char add_error[200] = "";       /**< chyba formuláře (přeložená) */

    std::string editing_name;                        /**< jméno symbolu s upravovanou buňkou */
    SymEditField editing_field = SymEditField::None; /**< upravovaný sloupec */
    char edit_buffer[256] = "";                      /**< text upravované buňky */
    bool edit_focus_pending = false;                 /**< dát fokus do pole úpravy */
    char edit_error[200] = "";                       /**< chyba úpravy (přeložená); kreslí se ve stavovém řádku */

    std::set<std::string> selected; /**< jména vybraných symbolů */

    bool confirm_clear_all = false;       /**< modál "Clear All Symbols?" */
    bool confirm_delete_selected = false; /**< modál "Delete Selected?" */

    char status[512] = "";     /**< text stavového řádku (přeložený) */
    bool status_error = false; /**< stavový řádek hlásí chybu */

    bool pending_focus_active = false; /**< čeká požadavek sym_window_focus_addr() */
    uint32_t pending_focus_addr = 0;   /**< adresa požadavku */
    int scroll_row = -1;               /**< řádek tabulky, na který se má v tomto snímku posunout; -1 = žádný */

    bool cache_valid = false;                  /**< mezipaměť odpovídá stavu při posledním přepočtu */
    unsigned cache_version = 0;                /**< verze databáze při přepočtu */
    size_t cache_total = 0;                    /**< počet symbolů při přepočtu */
    int cache_group = SYM_GROUP_ALL;           /**< skupina při přepočtu */
    char cache_filter[128] = "";               /**< text filtru při přepočtu */
    std::vector<uint32_t> shown;               /**< indexy symbolů (sym_db_get_by_index()), které prošly filtrem */
    size_t shown_selected = 0;                 /**< počet vybraných mezi zobrazenými */
    size_t group_counts[SYM_GROUP_COUNT] = {}; /**< počty symbolů ve skupinách (bez textového filtru) */
    int edit_row = -1;                         /**< řádek tabulky s upravovanou buňkou; -1 = žádný */
};

} /* namespace */

/** @brief Stav okna. */
static SymUiState g_su;

/**
 * @brief Nastaví text stavového řádku.
 * @param error true = hláška je chyba (kreslí se červeně).
 * @param fmt   Formát printf (přeložený).
 */
static void sym_status(bool error, const char *fmt, ...) G_GNUC_PRINTF(2, 3);
static void sym_status(bool error, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_su.status, sizeof(g_su.status), fmt, ap);
    va_end(ap);
    g_su.status_error = error;
}

/** @brief Zneplatní mezipaměť zobrazených řádků (po změně výběru nebo začátku úpravy; změnu databáze pozná verze). */
static void sym_cache_invalidate(void)
{
    g_su.cache_valid = false;
}

/* ================================================================
 * Zdroje, filtr, rozbor vstupu
 * ================================================================ */

/**
 * @brief Zkratka zdroje symbolu pro sloupec Source a seznam skupin.
 * @param src Zdroj symbolu.
 * @return Statický řetězec "LBL", "MAP", "NOI", "SYM" nebo "??" (neznámý zdroj).
 */
static const char *sym_source_label(en_SYM_SOURCE src)
{
    switch (src) {
        case SYM_SOURCE_LBL: return "LBL";
        case SYM_SOURCE_MAP: return "MAP";
        case SYM_SOURCE_NOI: return "NOI";
        case SYM_SOURCE_SJASMPLUS: return "SYM";
        default: return "??";
    }
}

/**
 * @brief Skupina levého panelu, do které symbol daného zdroje patří.
 * @param src Zdroj symbolu.
 * @return Hodnota SymGroup kromě SYM_GROUP_ALL.
 */
static int sym_source_group(en_SYM_SOURCE src)
{
    switch (src) {
        case SYM_SOURCE_LBL: return SYM_GROUP_LBL;
        case SYM_SOURCE_MAP: return SYM_GROUP_MAP;
        case SYM_SOURCE_NOI: return SYM_GROUP_NOI;
        case SYM_SOURCE_SJASMPLUS: return SYM_GROUP_SYM;
        default: return SYM_GROUP_OTHER;
    }
}

/**
 * @brief Projde symbol textovým filtrem?
 *
 * Hledá se podřetězec bez ohledu na velikost písmen ve jménu, v komentáři
 * a v adrese zapsané jako "0x%04X" (text "40" tedy najde i 0x40FF).
 *
 * @param s Záznam symbolu; nesmí být NULL a má platné jméno.
 * @return true = shoda (prázdný filtr propustí vše).
 */
static bool sym_filter_match(const st_SYMBOL *s)
{
    if (!g_su.filter[0]) return true;
    if (ui_filter_match(g_su.filter, s->name)) return true;
    if (s->comment && ui_filter_match(g_su.filter, s->comment)) return true;
    char addr_str[16];
    snprintf(addr_str, sizeof(addr_str), "0x%04X", (unsigned)s->addr);
    return ui_filter_match(g_su.filter, addr_str);
}

/**
 * @brief Rozebere hex adresu zapsanou jako "4042", "0x4042" nebo "#4042".
 *
 * Mezery a tabulátory na začátku se přeskočí; rozbor končí na konci textu
 * nebo na první mezeře za číslem.
 *
 * @param input Vstupní text; NULL = neplatný.
 * @param out   Výstup, zapisuje se jen při úspěchu; NULL = neplatný.
 * @return true = platný zápis v rozsahu 32 bitů.
 */
static bool sym_parse_hex_addr(const char *input, uint32_t *out)
{
    if (!input || !out) return false;
    while (*input == ' ' || *input == '\t') input++;
    if (!*input) return false;

    const char *p = input;
    if (p[0] == '#') p++;
    else if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) p += 2;
    if (!*p) return false;

    uint32_t val = 0;
    for (; *p && *p != ' ' && *p != '\t'; p++) {
        const char c = *p;
        int digit;
        if (c >= '0' && c <= '9') digit = c - '0';
        else if (c >= 'a' && c <= 'f') digit = 10 + (c - 'a');
        else if (c >= 'A' && c <= 'F') digit = 10 + (c - 'A');
        else return false;
        if (val > (0xFFFFFFFFu - (uint32_t)digit) / 16u) return false;
        val = val * 16u + (uint32_t)digit;
    }
    *out = val;
    return true;
}

/**
 * @brief Filtr znaků polí adresy: propustí právě znaky, které zná sym_parse_hex_addr().
 *
 * Hex číslice a znaky předpon "0x" a "#". Pole tak přijme všechny zápisy,
 * které radí chybová hláška formuláře.
 *
 * @param data Data zpětného volání ImGui (ImGuiInputTextFlags_CallbackCharFilter).
 * @return 0 = znak přijmout, 1 = zahodit.
 */
static int sym_addr_char_filter(ImGuiInputTextCallbackData *data)
{
    const ImWchar c = data->EventChar;
    const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F') || c == 'x' || c == 'X' || c == '#';
    return ok ? 0 : 1;
}

/**
 * @brief Je text platné jméno symbolu?
 *
 * Písmena, číslice, podtržítko, tečka a apostrof; první znak je písmeno,
 * podtržítko nebo tečka; nejvýš SYM_NAME_MAX znaků.
 *
 * @param name Jméno; NULL nebo prázdné = neplatné.
 * @return true = platné.
 */
static bool sym_name_is_valid(const char *name)
{
    if (!name || !*name) return false;
    const size_t len = strlen(name);
    if (len > SYM_NAME_MAX) return false;
    const char c0 = name[0];
    if (!((c0 >= 'a' && c0 <= 'z') || (c0 >= 'A' && c0 <= 'Z') || c0 == '_' || c0 == '.')) return false;
    for (size_t i = 1; i < len; i++) {
        const char c = name[i];
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '\'';
        if (!ok) return false;
    }
    return true;
}

/**
 * @brief Spočítá symboly se zdrojem LBL (ty zapisuje sym_db_save_lbl()).
 * @return Počet symbolů se zdrojem SYM_SOURCE_LBL.
 */
static int sym_count_lbl(void)
{
    const size_t total = sym_db_count();
    int n = 0;
    for (size_t i = 0; i < total; i++) {
        const st_SYMBOL *s = sym_db_get_by_index(i);
        if (s && s->name && s->source == SYM_SOURCE_LBL) n++;
    }
    return n;
}

/* ================================================================
 * Úprava buňky a formulář přidání
 * ================================================================ */

/** @brief Ukončí úpravu buňky bez zápisu. */
static void sym_cancel_edit(void)
{
    g_su.editing_name.clear();
    g_su.editing_field = SymEditField::None;
    g_su.edit_buffer[0] = '\0';
    g_su.edit_error[0] = '\0';
    g_su.edit_row = -1;
}

/**
 * @brief Přepočítá mezipaměť: seznam zobrazených řádků, počty skupin a počet vybraných mezi zobrazenými.
 *
 * Nic nedělá, když se od posledního přepočtu nezměnila verze databáze,
 * počet symbolů, text filtru ani skupina a mezipaměť nikdo nezneplatnil.
 * Jinak projde databázi jednou. Při přepočtu také zahodí z výběru jména,
 * která v databázi už nejsou, vrátí skupinu "??" na All, když takové
 * symboly zmizely, a ukončí úpravu buňky, jejíž řádek zmizel (smazání
 * odjinud) nebo ho skryl filtr.
 *
 * @post `shown`, `shown_selected`, `group_counts` a `edit_row` odpovídají databázi a filtru.
 */
static void sym_cache_refresh(void)
{
    const unsigned version = sym_db_get_version();
    const size_t total = sym_db_count();
    if (g_su.cache_valid && version == g_su.cache_version && total == g_su.cache_total && g_su.group == g_su.cache_group &&
        strcmp(g_su.filter, g_su.cache_filter) == 0)
        return;

    for (int pass = 0; pass < 2; pass++) {
        for (int g = 0; g < SYM_GROUP_COUNT; g++) g_su.group_counts[g] = 0;
        g_su.shown.clear();
        g_su.shown_selected = 0;
        g_su.edit_row = -1;
        std::set<std::string> alive;
        for (size_t i = 0; i < total; i++) {
            const st_SYMBOL *s = sym_db_get_by_index(i);
            if (!s || !s->name) continue;
            const int g = sym_source_group(s->source);
            g_su.group_counts[SYM_GROUP_ALL]++;
            g_su.group_counts[g]++;
            const bool sel = !g_su.selected.empty() && g_su.selected.count(s->name) > 0;
            if (sel) alive.insert(s->name);
            if (g_su.group != SYM_GROUP_ALL && g != g_su.group) continue;
            if (!sym_filter_match(s)) continue;
            if (!g_su.editing_name.empty() && g_su.editing_name == s->name) g_su.edit_row = (int)g_su.shown.size();
            if (sel) g_su.shown_selected++;
            g_su.shown.push_back((uint32_t)i);
        }
        if (alive.size() != g_su.selected.size()) g_su.selected.swap(alive);
        /* skupina "??" bez symbolů v panelu není: vrátit se na All a projít znovu */
        if (g_su.group != SYM_GROUP_OTHER || g_su.group_counts[SYM_GROUP_OTHER] > 0) break;
        g_su.group = SYM_GROUP_ALL;
    }
    if (!g_su.editing_name.empty() && g_su.edit_row < 0) sym_cancel_edit();

    g_su.cache_valid = true;
    g_su.cache_version = version;
    g_su.cache_total = total;
    g_su.cache_group = g_su.group;
    snprintf(g_su.cache_filter, sizeof(g_su.cache_filter), "%s", g_su.filter);
}

/** @brief Vyprázdní pole formuláře přidání. */
static void sym_add_form_reset(void)
{
    g_su.add_addr[0] = '\0';
    g_su.add_name[0] = '\0';
    g_su.add_comment[0] = '\0';
    g_su.add_error[0] = '\0';
}

/** @brief Rozbalí formulář přidání a dá fokus do pole Address. */
static void sym_add_form_open(void)
{
    g_su.add_form_open = true;
    g_su.add_focus_pending = true;
}

/** @brief Sbalí formulář přidání a zahodí rozepsané hodnoty. */
static void sym_add_form_close(void)
{
    sym_add_form_reset();
    g_su.add_form_open = false;
}

/**
 * @brief Založí uživatelský symbol z formuláře přidání (sym_db_add_user_label()).
 *
 * Při neplatné adrese, neplatném nebo už existujícím jménu a při chybě
 * databáze nastaví chybu formuláře a nic nezaloží.
 *
 * @return true = symbol byl založen a formulář vyprázdněn.
 */
static bool sym_add_form_submit(void)
{
    g_su.add_error[0] = '\0';
    uint32_t addr = 0;
    if (!sym_parse_hex_addr(g_su.add_addr, &addr)) {
        snprintf(g_su.add_error, sizeof(g_su.add_error), "%s", _("Invalid address (use hex 4042 / 0x4042 / #4042)"));
        return false;
    }
    if (!sym_name_is_valid(g_su.add_name)) {
        snprintf(g_su.add_error, sizeof(g_su.add_error), "%s", _("Invalid name (letters/digits/_/./',  no leading digit)"));
        return false;
    }
    /* sym_db_add_user_label() by symbol téhož jména mlčky přepsala */
    if (sym_db_lookup_by_name(g_su.add_name)) {
        snprintf(g_su.add_error, sizeof(g_su.add_error), _("Symbol '%s' already exists"), g_su.add_name);
        return false;
    }
    if (sym_db_add_user_label(addr, g_su.add_name, g_su.add_comment[0] ? g_su.add_comment : NULL) != 0) {
        snprintf(g_su.add_error, sizeof(g_su.add_error), "%s", _("Failed to add symbol (sym_db error)"));
        return false;
    }
    sym_add_form_reset();
    return true;
}

/**
 * @brief Začne úpravu buňky.
 * @param name  Jméno symbolu (řádek).
 * @param field Upravovaný sloupec.
 * @param text  Výchozí text pole úpravy.
 */
static void sym_begin_edit(const std::string &name, SymEditField field, const char *text)
{
    g_su.editing_name = name;
    g_su.editing_field = field;
    snprintf(g_su.edit_buffer, sizeof(g_su.edit_buffer), "%s", text ? text : "");
    g_su.edit_focus_pending = true;
    g_su.edit_error[0] = '\0';
    sym_cache_invalidate();
}

/**
 * @brief Přejmenuje symbol.
 *
 * Založí symbol nového jména se zdrojem LBL, stejnou adresou a komentářem
 * (sym_db_add_user_label(); banka se tím nastaví na 0). Původní symbol se
 * smaže jen tehdy, když měl zdroj LBL; importovaný symbol (MAP, NOI, SYM)
 * zůstává vedle nového. Odkazy na staré jméno jinde (breakpointy) se nemění.
 *
 * @param old_name Dosavadní jméno.
 * @param new_name Nové jméno.
 * @return true = hotovo nebo nebylo co dělat (stejné jméno, symbol mezitím zmizel);
 *         false = neplatné nebo obsazené jméno, edit_error nese důvod.
 */
static bool sym_apply_rename(const char *old_name, const char *new_name)
{
    if (strcmp(old_name, new_name) == 0) return true;
    if (!sym_name_is_valid(new_name)) {
        snprintf(g_su.edit_error, sizeof(g_su.edit_error), "%s", _("Invalid name"));
        return false;
    }
    if (sym_db_lookup_by_name(new_name)) {
        snprintf(g_su.edit_error, sizeof(g_su.edit_error), _("Name '%s' already exists"), new_name);
        return false;
    }
    const st_SYMBOL *s = sym_db_lookup_by_name(old_name);
    if (!s) return true;

    /* kopie: zápis do databáze může záznamy přesunout */
    const uint32_t addr = s->addr;
    const std::string comment = s->comment ? s->comment : "";
    const en_SYM_SOURCE src = s->source;
    sym_db_add_user_label(addr, new_name, comment.empty() ? NULL : comment.c_str());
    if (src == SYM_SOURCE_LBL) sym_db_remove_user_label(old_name);
    if (g_su.selected.erase(old_name) > 0) g_su.selected.insert(new_name);
    return true;
}

/**
 * @brief Změní adresu symbolu.
 *
 * sym_db_add_user_label() přepíše symbol téhož jména bez ohledu na jeho
 * zdroj: adresa je nová, zdroj LBL, banka 0, komentář zůstává.
 *
 * @param name     Jméno symbolu.
 * @param new_addr Nová adresa.
 */
static void sym_apply_addr_change(const char *name, uint32_t new_addr)
{
    const st_SYMBOL *s = sym_db_lookup_by_name(name);
    if (!s || s->addr == new_addr) return;
    const std::string comment = s->comment ? s->comment : "";
    sym_db_add_user_label(new_addr, name, comment.empty() ? NULL : comment.c_str());
}

/**
 * @brief Zapíše upravovanou buňku do databáze.
 *
 * Úprava komentáře povýší symbol na zdroj LBL (sym_db_set_comment()).
 *
 * @return true = zapsáno (nebo nebylo co zapsat) a úprava skončila;
 *         false = neplatný vstup, úprava pokračuje a edit_error nese důvod.
 */
static bool sym_apply_edit(void)
{
    if (g_su.editing_name.empty()) return true;
    const std::string name = g_su.editing_name;

    if (g_su.editing_field == SymEditField::Name) {
        if (!sym_apply_rename(name.c_str(), g_su.edit_buffer)) return false;
    } else if (g_su.editing_field == SymEditField::Addr) {
        uint32_t new_addr = 0;
        if (!sym_parse_hex_addr(g_su.edit_buffer, &new_addr)) {
            snprintf(g_su.edit_error, sizeof(g_su.edit_error), "%s", _("Invalid address"));
            return false;
        }
        sym_apply_addr_change(name.c_str(), new_addr);
    } else if (g_su.editing_field == SymEditField::Comment) {
        sym_db_set_comment(name.c_str(), g_su.edit_buffer);
    }
    sym_cancel_edit();
    sym_cache_invalidate();
    return true;
}

/* ================================================================
 * Akce
 * ================================================================ */

/**
 * @brief Otevře souborový dialog okna.
 * @param key       Klíč dialogu (SymLoadDialog, SymSaveDialog, SymDefaultLblDialog).
 * @param title     Přeložený titulek.
 * @param filters   Filtr přípon.
 * @param path      Výchozí cesta dialogu.
 * @param overwrite true = dialog ukládání (s dotazem na přepsání).
 */
static void sym_open_file_dialog(const char *key, const char *title, const char *filters, const char *path, bool overwrite)
{
    IGFD::FileDialogConfig config;
    config.path = path;
    config.countSelectionMax = 1;
    config.flags = ImGuiFileDialogFlags_Modal | ImGuiFileDialogFlags_DontShowHiddenFiles;
    if (overwrite) config.flags |= ImGuiFileDialogFlags_ConfirmOverwrite;
    imgui_filechooser_prepare_config(BASEUI_FCHOOSER_CAT_DBG_SYMBOLS, config);
    ImGuiFileDialog::Instance()->OpenDialog(key, title, filters, config);
}

/**
 * @brief Načte symboly ze souboru (sym_db_load_auto(), formát podle přípony) a výsledek napíše do stavového řádku.
 *
 * Načtení symboly přidává k dosavadním; symbol téhož jména přepíše jen
 * zdroj stejné nebo vyšší priority (pravidlo databáze).
 *
 * @param path Cesta k souboru .noi, .map, .sym nebo .lbl.
 */
static void sym_action_load(const char *path)
{
    const int n = sym_db_load_auto(path);
    if (n >= 0) sym_status(false, _("Loaded %d symbols from %s"), n, path);
    else sym_status(true, _("Load failed: %s"), path);
}

/**
 * @brief Uloží symboly se zdrojem LBL do souboru (sym_db_save_lbl()) a výsledek napíše do stavového řádku.
 * @param path Cesta k souboru .lbl.
 */
static void sym_action_save(const char *path)
{
    if (sym_db_save_lbl(path) >= 0) sym_status(false, _("Saved %d LBL symbols to %s"), sym_count_lbl(), path);
    else sym_status(true, _("Save failed: %s"), path);
}

/** @brief Načte výchozí soubor .lbl (sym_db_load_default_lbl()) a výsledek napíše do stavového řádku. */
static void sym_action_load_default(void)
{
    const int n = sym_db_load_default_lbl();
    if (n >= 0) sym_status(false, _("Loaded %d symbols from default .lbl"), n);
    else sym_status(true, "%s", _("Default .lbl load failed (file missing?)"));
}

/** @brief Uloží symboly se zdrojem LBL do výchozího souboru .lbl (sym_db_save_default_lbl()) a výsledek napíše do stavového řádku. */
static void sym_action_save_default(void)
{
    if (sym_db_save_default_lbl() >= 0) sym_status(false, _("Saved %d LBL symbols to default .lbl"), sym_count_lbl());
    else sym_status(true, "%s", _("Default .lbl save failed"));
}

/**
 * @brief Smaže jeden symbol (jakéhokoli zdroje) a uklidí po něm stav okna.
 * @param name Jméno symbolu.
 */
static void sym_delete_one(const std::string &name)
{
    g_su.selected.erase(name);
    if (g_su.editing_name == name) sym_cancel_edit();
    sym_db_remove_user_label(name.c_str());
    sym_cache_invalidate();
}

/** @brief Smaže všechny vybrané symboly (jakéhokoli zdroje). */
static void sym_delete_selected(void)
{
    const std::vector<std::string> to_del(g_su.selected.begin(), g_su.selected.end());
    for (const auto &nm : to_del) sym_delete_one(nm);
    g_su.selected.clear();
}

/** @brief Požadavek na smazání vybraných: jeden řádek hned, víc řádků s dotazem. */
static void sym_request_delete_selected(void)
{
    if (g_su.selected.empty()) return;
    if (g_su.selected.size() > 1) g_su.confirm_delete_selected = true;
    else sym_delete_selected();
}

/**
 * @brief Vyřídí čekající požadavek sym_window_focus_addr().
 *
 * Smaže textový filtr, vrátí skupinu na All, vybere symbol, který pro
 * adresu vrací sym_db_lookup_by_addr() (banka 0), a určí řádek, na který
 * se tabulka v tomto snímku posune: první zobrazený symbol s touto
 * adresou. Bez takového symbolu zůstane jen smazaný filtr.
 *
 * @post `scroll_row` je index řádku, nebo -1; mezipaměť je přepočítaná.
 */
static void sym_consume_focus_request(void)
{
    if (!g_su.pending_focus_active) return;
    g_su.pending_focus_active = false;
    const uint32_t addr = g_su.pending_focus_addr;
    g_su.filter[0] = '\0';
    g_su.group = SYM_GROUP_ALL;
    const st_SYMBOL *target = sym_db_lookup_by_addr(addr, 0);
    if (target && target->name) {
        g_su.selected.clear();
        g_su.selected.insert(target->name);
    }
    sym_cache_invalidate();
    sym_cache_refresh();
    for (size_t row = 0; row < g_su.shown.size(); row++) {
        const st_SYMBOL *s = sym_db_get_by_index(g_su.shown[row]);
        if (s && s->addr == addr) {
            g_su.scroll_row = (int)row;
            break;
        }
    }
}

/* ================================================================
 * Části okna
 * ================================================================ */

/**
 * @brief Nabídková lišta okna: "File".
 * @param total_count Počet všech symbolů.
 */
static void sym_render_menubar(size_t total_count)
{
    if (!ui_tool_menubar_begin()) return;
    if (ImGui::BeginMenu(_L("File##sym_menu_file"))) {
        if (ImGui::MenuItem(_L("Load...##sym_load"))) sym_open_file_dialog("SymLoadDialog", _("Load Symbols From..."), ".noi,.map,.sym,.lbl,.*", ".", false);
        ui_tooltip(_("Load symbols from .noi / .map / .sym / .lbl file"));
        if (ImGui::MenuItem(_L("Save .lbl As...##sym_save"))) sym_open_file_dialog("SymSaveDialog", _("Save .lbl As..."), ".lbl", ".", true);
        ui_tooltip(_("Save current LBL labels to .lbl file"));
        ImGui::Separator();

        bool auto_load = sym_db_get_auto_load_lbl() != 0;
        if (ImGui::MenuItem(_L("Auto Load on Start##sym_auto_load"), NULL, &auto_load)) sym_db_set_auto_load_lbl(auto_load ? 1 : 0);
        ui_tooltip(_("Load default .lbl file when emulator starts."));
        bool auto_save = sym_db_get_auto_save_lbl() != 0;
        if (ImGui::MenuItem(_L("Auto Save on Exit##sym_auto_save"), NULL, &auto_save)) sym_db_set_auto_save_lbl(auto_save ? 1 : 0);
        ui_tooltip(_("Save LBL symbols to default .lbl on exit."));

        const char *cur = sym_db_get_default_lbl_file();
        const bool has_default = cur && cur[0];
        if (ImGui::MenuItem(_L("Default File...##sym_persist_browse")))
            sym_open_file_dialog("SymDefaultLblDialog", _("Select Default .lbl File"), ".lbl,.*", has_default ? cur : ".", false);
        /* cesta výchozího souboru zašedle pod položkou, odsazená na text položek */
        ImGui::Indent();
        if (has_default) ui_path_text_colored(cur, ui_px(SYM_MENU_PATH_W), UI_COL_TEXT_SECONDARY);
        else ImGui::TextDisabled("%s", _("(unset)"));
        ImGui::Unindent();
        if (ImGui::MenuItem(_L("Load Default Now##sym_persist_load_now"))) sym_action_load_default();
        if (ImGui::MenuItem(_L("Save Default Now##sym_persist_save_now"))) sym_action_save_default();
        ImGui::Separator();

        if (ImGui::MenuItem(_L("Clear All...##sym_clear_all"), NULL, false, total_count > 0)) g_su.confirm_clear_all = true;
        ui_tooltip(_("Wipe all symbols (LBL + imported)"));
        ImGui::EndMenu();
    }
    ui_tool_menubar_end();
}

/**
 * @brief Nástrojová lišta: Add, filtr, vpravo počet vybraných a Delete.
 * @param total_count Počet všech symbolů.
 */
static void sym_render_toolbar(size_t total_count)
{
    ui_toolbar_begin("sym_toolbar");
    if (ui_toolbar_button(_L("Add##sym_add_toggle"), ICON_LC_PLUS, true, _("Add new user label"))) {
        if (g_su.add_form_open) sym_add_form_close();
        else sym_add_form_open();
    }
    ui_filter_field("sym_filter", g_su.filter, sizeof(g_su.filter), _("Filter by name, comment or address"), g_su.shown.size(), total_count,
                    SYM_FILTER_W);
    ui_tooltip(_("Filter visible symbols (case-insensitive). "
                 "Matches name, comment, and address hex (e.g. \"40\" matches 0x40FF)."));

    ui_toolbar_right();
    char sel[64];
    snprintf(sel, sizeof(sel), _("%zu selected"), g_su.selected.size());
    ui_toolbar_text(sel);
    if (ui_toolbar_button(_L("Delete##sym_bulk_delete"), ICON_LC_TRASH_2, !g_su.selected.empty(),
                          _("Delete selected symbols (asks first when more than one).")))
        sym_request_delete_selected();
    ui_toolbar_end();
}

/**
 * @brief Řádek formuláře přidání pod lištou: Address, Name, Comment, Cancel a Add.
 *
 * Enter v kterémkoli poli přidá, Esc (fokus ve formuláři) formulář zavře.
 * Chyba se píše červeně pod řádek.
 */
static void sym_render_add_form(void)
{
    if (!g_su.add_form_open) return;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, UI_COL_CARD);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui_px(UI_ROW_GAP), ui_px(UI_ROW_GAP)));
    if (ImGui::BeginChild("##sym_add_form", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding)) {
        ui_layout_push();
        ImGui::PushStyleColor(ImGuiCol_FrameBg, UI_COL_PANEL);
        const float gap = ui_px(UI_ROW_GAP);
        const char *cancel_lbl = _L("Cancel##sym_add_cancel");
        const char *add_lbl = _L("Add##sym_add_ok");
        const float buttons_w = ui_button_icon_fit_width(cancel_lbl, NULL) + gap + ui_button_icon_fit_width(add_lbl, NULL);
        bool submit = false;

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(_("Address"));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ui_field_width("0x00000000"));
        if (g_su.add_focus_pending) {
            ImGui::SetKeyboardFocusHere();
            g_su.add_focus_pending = false;
        }
        {
            UiMonoFontScope mono;
            if (ImGui::InputText("##sym_add_addr", g_su.add_addr, sizeof(g_su.add_addr),
                                 ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackCharFilter, sym_addr_char_filter))
                submit = true;
        }
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(_("Name"));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ui_px(SYM_ADD_NAME_W));
        {
            UiMonoFontScope mono;
            if (ImGui::InputText("##sym_add_name", g_su.add_name, sizeof(g_su.add_name), ImGuiInputTextFlags_EnterReturnsTrue)) submit = true;
        }
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(_("Comment"));
        ImGui::SameLine();
        float comment_w = ImGui::GetContentRegionAvail().x - buttons_w - gap;
        if (comment_w < ui_px(SYM_ADD_COMMENT_MIN_W)) comment_w = ui_px(SYM_ADD_COMMENT_MIN_W);
        ImGui::SetNextItemWidth(comment_w);
        if (ImGui::InputText("##sym_add_cmt", g_su.add_comment, sizeof(g_su.add_comment), ImGuiInputTextFlags_EnterReturnsTrue)) submit = true;
        ImGui::SameLine();
        const bool cancel = ui_button(cancel_lbl, UI_BUTTON_DEFAULT);
        ImGui::SameLine();
        if (ui_button(add_lbl, UI_BUTTON_PRIMARY)) submit = true;

        if (g_su.add_error[0]) {
            ImGui::PushFont(NULL, UI_FONT_SMALL);
            ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_RED_TEXT);
            ImGui::TextWrapped("%s", g_su.add_error);
            ImGui::PopStyleColor();
            ImGui::PopFont();
        }
        ImGui::PopStyleColor();
        ui_layout_pop();

        /* bez hierarchie popupů: Esc v dotazu nebo roletě nad oknem patří jim, formulář nezavírá */
        const bool esc = ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows | ImGuiFocusedFlags_NoPopupHierarchy) && ImGui::IsKeyPressed(ImGuiKey_Escape, false);
        if (submit) {
            if (sym_add_form_submit()) g_su.add_form_open = false;
            else g_su.add_focus_pending = true;
        } else if (cancel || esc) {
            sym_add_form_close();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

/**
 * @brief Pole úpravy buňky přes šířku buňky; Enter a ztráta fokusu zapíšou, Esc při fokusu v poli úpravu zruší.
 *
 * Pole má výšku prvku UI_CONTROL_H a řádek tabulky nezvyšuje; chyba zápisu
 * se proto píše do stavového řádku (edit_error) a úprava pokračuje.
 *
 * @param mono true = neproporcionálním písmem.
 * @param addr true = pole adresy (propustí jen znaky hex adresy a jejích předpon).
 */
static void sym_render_edit_field(bool mono, bool addr)
{
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (g_su.edit_focus_pending) {
        ImGui::SetKeyboardFocusHere();
        g_su.edit_focus_pending = false;
    }
    ImFont *font = mono ? ui_font_mono() : NULL;
    if (font) ImGui::PushFont(font, 0.0f);
    ImGuiInputTextFlags flags = ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll;
    if (addr) flags |= ImGuiInputTextFlags_CallbackCharFilter;
    const bool enter = ImGui::InputText("##sym_edit", g_su.edit_buffer, sizeof(g_su.edit_buffer), flags, addr ? sym_addr_char_filter : NULL);
    if (font) ImGui::PopFont();
    const bool deactivated = ImGui::IsItemDeactivated();
    if (enter) {
        if (!sym_apply_edit()) g_su.edit_focus_pending = true;
    } else if (deactivated) {
        /* pole ztratilo fokus: Esc (zpracoval ho InputText tohoto pole) ruší, cokoli jiného zapisuje */
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) sym_cancel_edit();
        else if (!sym_apply_edit()) g_su.edit_focus_pending = true;
    }
}

/**
 * @brief Vykreslí řádek tabulky pro jeden symbol.
 *
 * Řádek se kreslí vždy (i pro index, který mezitím přestal platit), aby
 * clipper dostal přesně tolik řádků, kolik ohlásil seznam zobrazených.
 *
 * @param idx            Index symbolu v databázi.
 * @param pending_delete Výstup: jméno symbolu, u kterého uživatel stiskl křížek; smí být NULL.
 * @pre Uvnitř otevřené tabulky nástroje.
 */
static void sym_render_row(size_t idx, std::string *pending_delete)
{
    const st_SYMBOL *s = sym_db_get_by_index(idx);
    if (!s || !s->name) {
        ui_tool_table_row(false);
        return;
    }
    /* kopie: zápis do databáze během řádku může záznamy přesunout */
    const std::string row_name = s->name;
    const uint32_t row_addr = s->addr;
    const unsigned row_bank = s->bank_id;
    const en_SYM_SOURCE row_source = s->source;
    const std::string row_comment = s->comment ? s->comment : "";
    const en_DBGAPI_CMD_ORIGIN row_origin = s->cmd_origin;
    bool selected = g_su.selected.count(row_name) > 0;
    const bool editing = (g_su.editing_name == row_name);
    bool dbl = false;

    ImGui::PushID(row_name.c_str());
    ui_tool_table_row(selected);

    if (ui_checkbox("##sym_sel", &selected)) {
        if (selected) g_su.selected.insert(row_name);
        else g_su.selected.erase(row_name);
        sym_cache_invalidate();
    }

    ImGui::TableSetColumnIndex(1);
    owner_badge_render_cell(row_origin);

    ImGui::TableSetColumnIndex(2);
    if (editing && g_su.editing_field == SymEditField::Name) {
        sym_render_edit_field(true, false);
    } else {
        ui_tool_cell_text("##name", row_name.c_str(), UI_COL_TEXT, true, false, &dbl);
        ui_tooltip(_("Double-click to rename. Existing references "
                     "(BPs / disasm) keep old name unless you also "
                     "remove the old symbol manually."));
        if (dbl) sym_begin_edit(row_name, SymEditField::Name, row_name.c_str());
    }

    ImGui::TableSetColumnIndex(3);
    if (editing && g_su.editing_field == SymEditField::Addr) {
        sym_render_edit_field(true, true);
    } else {
        ui_tool_cell_hex("##addr", (unsigned)row_addr, 4, &dbl);
        ui_tooltip(_("Double-click to relocate (= change address)"));
        if (dbl) {
            char addr_buf[16];
            snprintf(addr_buf, sizeof(addr_buf), "0x%04X", (unsigned)row_addr);
            sym_begin_edit(row_name, SymEditField::Addr, addr_buf);
        }
    }

    ImGui::TableSetColumnIndex(4);
    char bank_buf[8];
    snprintf(bank_buf, sizeof(bank_buf), "%u", row_bank);
    ui_tool_cell_text("##bank", bank_buf, UI_COL_TEXT, true, false, NULL);

    ImGui::TableSetColumnIndex(5);
    ui_tool_cell_text("##source", sym_source_label(row_source), UI_COL_TEXT_SECONDARY, false, false, NULL);

    ImGui::TableSetColumnIndex(6);
    if (editing && g_su.editing_field == SymEditField::Comment) {
        sym_render_edit_field(false, false);
    } else {
        ui_tool_cell_text("##comment", row_comment.c_str(), UI_COL_TEXT, false, false, &dbl);
        ui_tooltip(_("Double-click to edit comment "
                     "(auto-promotes symbol to LBL source)"));
        if (dbl) sym_begin_edit(row_name, SymEditField::Comment, row_comment.c_str());
    }

    ImGui::TableSetColumnIndex(7);
    if (ui_tool_icon_button("##sym_row_del", ICON_LC_X, "x", _("Remove this symbol")) && pending_delete) *pending_delete = row_name;

    ImGui::PopID();
}

/**
 * @brief Šířka sloupce podle textu záhlaví (verzálky, UI_FONT_SMALL), nejméně zadané minimum.
 * @param label       Jméno sloupce; část od "##" se nepočítá.
 * @param min_logical Nejmenší šířka v logických px.
 * @return Šířka v pixelech.
 * @pre Uvnitř snímku ImGui.
 */
static float sym_header_width(const char *label, float min_logical)
{
    char shown[64], upper[64];
    const char *end = ImGui::FindRenderedTextEnd(label);
    snprintf(shown, sizeof(shown), "%.*s", (int)(end - label), label);
    ui_text_upper(upper, sizeof(upper), shown);
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    const float w = ceilf(ImGui::CalcTextSize(upper).x);
    ImGui::PopFont();
    return ImMax(w, ui_px(min_logical));
}

/**
 * @brief Tabulka zobrazených symbolů, nebo prázdný stav.
 *
 * Prázdný stav: vybraný zdroj (MAP, NOI, ...) nemá žádný symbol (tlačítko
 * Show All vybere všechny zdroje; textový filtr se nemění, za prázdnou
 * tabulku nemůže), jinak filtr bez shody (Clear Filter smaže text i výběr
 * zdroje).
 *
 * Kreslí se jen řádky ve výřezu (ImGuiListClipper); řádek s upravovanou
 * buňkou a řádek, na který se má posunout, se kreslí vždy. "Vybrat vše"
 * v záhlaví se týká jen zobrazených řádků (text filtru a skupina); výběr
 * skrytých řádků se nemění.
 *
 * @pre Mezipaměť je přepočítaná (sym_cache_refresh()).
 */
static void sym_render_table(void)
{
    if (g_su.shown.empty() && g_su.group != SYM_GROUP_ALL && g_su.group_counts[g_su.group] == 0) {
        /* zdroj bez symbolů: textový filtr za prázdnou tabulku nemůže, nabídnout návrat na všechny zdroje */
        if (ui_empty_state_ex(ICON_LC_TAGS, _("No symbols from this source."),
                              _("Load a symbol file of this type with File > Load..., or show all sources."),
                              _L("Show All##sym_empty_all"), NULL))
            g_su.group = SYM_GROUP_ALL;
        ui_test_mark("sym.empty_action");
        return;
    }
    if (g_su.shown.empty()) {
        if (ui_empty_state_ex(ICON_LC_SEARCH, _("No rows match the filter."), NULL, _L("Clear Filter##sym_empty_clear"), NULL)) {
            g_su.filter[0] = '\0';
            g_su.group = SYM_GROUP_ALL;
        }
        ui_test_mark("sym.empty_action");
        return;
    }
    if (!ui_tool_table_begin("###sym_tbl", 8, ImGuiTableFlags_NoSavedSettings)) return;
    const char *own_lbl = _L("Own##sym_col_owner");
    ImGui::TableSetupColumn("##sel", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoResize, ui_px(UI_CHECKBOX_SIZE));
    ImGui::TableSetupColumn(own_lbl, ImGuiTableColumnFlags_WidthFixed, sym_header_width(own_lbl, SYM_COL_OWN_MIN_W));
    ImGui::TableSetupColumn(_("Name"), ImGuiTableColumnFlags_WidthFixed, ui_px(SYM_COL_NAME_W));
    ImGui::TableSetupColumn(_("Address"), ImGuiTableColumnFlags_WidthFixed, ImMax(sym_header_width(_("Address"), 0.0f), ui_field_width("0x0000")));
    ImGui::TableSetupColumn(_("Bank"), ImGuiTableColumnFlags_WidthFixed, sym_header_width(_("Bank"), SYM_COL_BANK_MIN_W));
    ImGui::TableSetupColumn(_("Source"), ImGuiTableColumnFlags_WidthFixed, sym_header_width(_("Source"), SYM_COL_SOURCE_MIN_W));
    ImGui::TableSetupColumn(_("Comment"), ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableSetupColumn("##del", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoResize, ui_px(UI_CONTROL_H));
    ui_tool_table_headers();
    ImGui::TableSetColumnIndex(0);
    const int sel_all = ui_select_all_header("##sym_selall", g_su.shown_selected, g_su.shown.size());
    if (sel_all >= 0) {
        /* jen zobrazené řádky (jako dřív): výběr skrytých filtrem nebo skupinou se nemění */
        for (const uint32_t idx : g_su.shown) {
            const st_SYMBOL *s = sym_db_get_by_index(idx);
            if (!s || !s->name) continue;
            if (sel_all) g_su.selected.insert(s->name);
            else g_su.selected.erase(s->name);
        }
        sym_cache_invalidate();
    }

    std::string pending_delete;
    ImGuiListClipper clipper;
    clipper.Begin((int)g_su.shown.size());
    /* pole úpravy se musí kreslit i mimo výřez, jinak by nepoznalo ztrátu fokusu */
    if (g_su.edit_row >= 0) clipper.IncludeItemByIndex(g_su.edit_row);
    if (g_su.scroll_row >= 0) clipper.IncludeItemByIndex(g_su.scroll_row);
    while (clipper.Step()) {
        for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; row++) {
            sym_render_row(g_su.shown[(size_t)row], &pending_delete);
            if (row == g_su.scroll_row) ImGui::SetScrollHereY(0.5f);
        }
    }
    /* mazání až po vykreslení: indexy v seznamu zobrazených platí po celý průchod */
    if (!pending_delete.empty()) sym_delete_one(pending_delete);
    ui_tool_table_end();
}

/**
 * @brief Tělo okna: vlevo seznam skupin podle zdroje, vpravo tabulka; bez symbolů prázdný stav.
 * @param total_count Počet všech symbolů.
 * @pre Mezipaměť je přepočítaná (sym_cache_refresh()).
 */
static void sym_render_body(size_t total_count)
{
    if (total_count == 0) {
        if (ui_empty_state(ICON_LC_TAGS, _("No symbols yet"), _("Add a label here, or import a .noi, .map, .sym or .lbl file with File > Load..."),
                           _L("Add Symbol##sym_empty_add")))
            sym_add_form_open();
        return;
    }
    const char *names[SYM_GROUP_COUNT] = {_("All"), "LBL", "MAP", "NOI", "SYM", "??"};
    const int groups = (g_su.group_counts[SYM_GROUP_OTHER] > 0) ? SYM_GROUP_COUNT : SYM_GROUP_OTHER;
    const int clicked = ui_group_list("##sym_groups", _("Source"), names, g_su.group_counts, groups, g_su.group, SYM_GROUPS_W);
    if (clicked >= 0 && clicked != g_su.group) {
        g_su.group = clicked;
        sym_cache_refresh();
    }
    ImGui::SameLine(0.0f, 0.0f);
    if (ImGui::BeginChild("##sym_table_pane", ImVec2(0.0f, 0.0f))) sym_render_table();
    ImGui::EndChild();
}

/** @brief Potvrzovací modály okna: smazání všech symbolů a smazání vybraných. */
static void sym_render_modals(void)
{
    char text[512];

    snprintf(text, sizeof(text), _("Wipe all %zu symbols (LBL + imported)?"), sym_db_count());
    if (ui_confirm_modal("sym_confirm_clear_all", &g_su.confirm_clear_all, _("Clear All Symbols?"), text, _L("Clear All##sym_clear_all_confirm_ok"),
                         true) == 1) {
        sym_db_clear();
        g_su.selected.clear();
        sym_cancel_edit();
        sym_cache_invalidate();
    }

    snprintf(text, sizeof(text), _("Delete %zu selected symbols?"), g_su.selected.size());
    if (ui_confirm_modal("sym_confirm_delete_selected", &g_su.confirm_delete_selected, _("Delete Selected?"), text,
                         _L("Delete##sym_del_sel_confirm_ok"), true) == 1)
        sym_delete_selected();
}

/** @brief Souborové dialogy okna: načtení symbolů, uložení .lbl a volba výchozího souboru .lbl. */
static void sym_render_file_dialogs(void)
{
    ImGuiFileDialog *fd = ImGuiFileDialog::Instance();
    if (ui_file_dialog_display("SymLoadDialog")) {
        if (fd->IsOk()) sym_action_load(fd->GetFilePathName().c_str());
        fd->Close();
    }
    if (ui_file_dialog_display("SymSaveDialog")) {
        if (fd->IsOk()) sym_action_save(fd->GetFilePathName().c_str());
        fd->Close();
    }
    /* jen nastaví klíč konfigurace; soubor se zapíše při ukončení nebo položkou "Save Default Now" */
    if (ui_file_dialog_display("SymDefaultLblDialog")) {
        if (fd->IsOk()) {
            const std::string path = fd->GetFilePathName();
            sym_db_set_default_lbl_file(path.c_str());
            sym_status(false, _("Default .lbl = %s"), path.c_str());
        }
        fd->Close();
    }
}

/**
 * @brief Vykreslí okno Symbols.
 *
 * @param p_open Příznak otevření okna; křížek ho nastaví na false. NULL nebo false = nic se nekreslí.
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
void sym_window_render(bool *p_open)
{
    if (!p_open || !*p_open) return;

    const st_UI_WINDOW_SPEC spec = {_("Symbols###sym_main"), "sym_main", SYM_WIN_W, SYM_WIN_H, SYM_WIN_MIN_W, SYM_WIN_MIN_H,
                                    ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_MenuBar, UI_WINDOW_PLACE_PORTRAIT, UI_WINDOW_KIND_TOOL};
    if (!ui_window_begin(&spec, p_open)) {
        ui_window_end();
        return;
    }

    g_su.scroll_row = -1;
    sym_consume_focus_request();
    sym_cache_refresh();
    const size_t total_count = sym_db_count();

    /* klávesa Delete = tlačítko Delete; ne při psaní do pole a ne pod otevřeným popupem */
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && ImGui::GetActiveID() == 0 && !ImGui::GetIO().WantTextInput &&
        ImGui::IsKeyPressed(ImGuiKey_Delete, false))
        sym_request_delete_selected();

    sym_render_menubar(total_count);
    sym_render_toolbar(total_count);
    sym_render_add_form();
    /* lišta a formulář mohly změnit filtr, výběr nebo databázi: tělo kreslit nad čerstvým seznamem */
    sym_cache_refresh();

    if (ImGui::BeginChild("##sym_body", ImVec2(0.0f, -ui_statusline_height()))) sym_render_body(sym_db_count());
    ImGui::EndChild();
    const bool edit_error = g_su.edit_error[0] != '\0';
    ui_statusline(edit_error ? g_su.edit_error : g_su.status, edit_error || g_su.status_error, NULL);

    sym_render_modals();
    sym_render_file_dialogs();
    ui_window_end();
}

/** @brief Přepne viditelnost okna Symbols. */
void sym_window_show_hide(void)
{
    g_gui->showSymbolsWindow = !g_gui->showSymbolsWindow;
}

/**
 * @brief Otevře okno a požádá o posun na symbol s danou adresou.
 *
 * Požadavek vyřídí sym_window_render() v příštím snímku
 * (sym_consume_focus_request()). Čekání nese samostatný příznak, protože
 * adresa 0x0000 je platný cíl.
 *
 * @param addr Adresa CPU.
 * @pre UI vlákno.
 */
extern "C" void sym_window_focus_addr(uint16_t addr)
{
    g_gui->showSymbolsWindow = true;
    g_su.pending_focus_active = true;
    g_su.pending_focus_addr = (uint32_t)addr;
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
