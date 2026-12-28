/**
 * @file dasm_window.cpp
 * @brief Okno Disassembler: statický výpis zadaného rozsahu adres s automatickými návěštími a export do zdrojového textu.
 *
 * Shora dolů: nabídky File (Save..., Copy to Clipboard) a View (Heatmap...,
 * Browse Symbols...), nástrojová lišta (From a To s předponou 0x v poli,
 * hlavní tlačítko Disassemble, štítky Symbols a Heatmap data, vpravo Copy
 * a Save...), pruh upozornění, když pole neodpovídají vypsanému výpisu,
 * tabulka výpisu (Address, Bytes, Label, Instruction) a stavový řádek
 * (výsledek poslední akce nebo počty, vpravo banka, vypsaný rozsah
 * a dialekt exportu).
 *
 * Výpis vzniká jen na vyžádání (Disassemble, F5, Refresh v pruhu
 * upozornění, "Focus to target" v nabídce řádku) a sám se neobnovuje.
 * Okno si pamatuje volby, se kterými vznikl (st_DASM_LISTING_PARAMS),
 * a obsah paměti rozsahu v okamžiku výpisu. Save a Copy exportují vždy
 * vypsaný výpis: jeho rozsah, jeho návěští a tytéž bajty, které tabulka
 * ukazuje; změněná pole se uplatní až po Refresh (pruh upozornění to říká).
 *
 * Text instrukcí v tabulce skládá z80_dasm_to_str_sym() ve výchozím formátu
 * knihovny (z80_dasm_format_default()); export se řídí zvoleným dialektem
 * (pasmo, sjasmplus, sdcc-asz80). Obojí okno nemění.
 *
 * Paměť se čte přes debugger_memory_read_byte() (aktuální mapování CPU, bez
 * vedlejších efektů) přímo z UI vlákna, bez příkazu dbgapi a bez zastavení
 * emulace (inventura V155; důsledek za běhu [neověřeno]).
 *
 * @par Vlákna
 * Jen UI vlákno.
 *
 * ----------------------------- License -------------------------------------
 *
 * GPL-3.0-or-later.
 *
 * ---------------------------------------------------------------------------
 */

#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include "dasm_window.h"
#include "dasm_window_logic.h"

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "libs/igfd/ImGuiFileDialog.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#include "i18n.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/symbols/symdb_bridge.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_shortcut.h"
#include "ui-imgui/uikit/ui_window.h"

#include <glib.h>
#include <glib/gstdio.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

extern "C" {
#include "libs/dasm-z80/z80_dasm.h"
#include "emulator/debugger/debugger.h"
#include "emulator/debugger/dasm_export.h"
#include "emulator/debugger/mhmap.h"
#include "emulator/debugger/symbols/sym_db.h"
#include "ui-imgui/debugger/dbgapi_helpers.h"
#include "libs/cpu-z80/z80.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgelement.h"
}

/** @brief Výchozí šířka okna v logických px. */
#define DASM_WIN_W 900.0f
/** @brief Výchozí výška okna v logických px. */
#define DASM_WIN_H 540.0f
/** @brief Nejmenší šířka okna v logických px. */
#define DASM_WIN_MIN_W 640.0f
/** @brief Nejmenší výška okna v logických px. */
#define DASM_WIN_MIN_H 300.0f
/** @brief Šířka pole cesty v modálu uložení v logických px. */
#define DASM_SAVE_PATH_W 360.0f
/** @brief Největší počet návěští jednoho výpisu (dasm_export_collect_labels()). */
#define DASM_MAX_LABELS 2048
/** @brief Největší počet řádků výpisu (rozsah 64 KB má nejvýš 65536 instrukcí). */
#define DASM_MAX_ROWS 70000
/** @brief Délka textu stavového řádku a chyby modálu včetně nuly. */
#define DASM_STATUS_LEN 640
/** @brief Klíč souborového dialogu modálu uložení (ImGuiFileDialog). */
#define DASM_FD_SAVE "DasmSavePicker"
/** @brief Délka nejdelšího návěští, podle kterého se počítá výchozí šířka sloupce Label (delší se zkrátí výpustkou). */
#define DASM_LABEL_COL_CHARS 20

namespace {

/**
 * @brief Jeden řádek výpisu.
 *
 * Vyplní ho dasm_window_run(); text instrukce je předem složený, kreslení
 * ho jen vypisuje.
 */
struct DasmRow {
    uint16_t addr;          /**< Adresa instrukce. */
    uint16_t target_addr;   /**< Statický cíl skoku nebo volání (z80_dasm_target_addr()), 0xFFFF = žádný. */
    uint8_t bytes[4];       /**< Bajty instrukce (nejvýš 4). */
    uint8_t num_bytes;      /**< Délka instrukce v bajtech (1 až 4). */
    char mnemonic[64];      /**< Text instrukce s operandy (cíle nahrazené jmény návěští). */
};

/**
 * @brief Stav okna Disassembler (jediná instance).
 *
 * Pole (`range_*`, `use_*`) drží to, co uživatel nastavil; vypsaný výpis
 * (`listed`, `shown`, `rows`, `labels`, `snap`) vzniká jen v
 * dasm_window_run() a do příštího výpisu se nemění.
 *
 * Invarianty: `listed` == false => `rows`, `labels` a `snap` jsou prázdné;
 * `listed` == true => `shown.from <= shown.to`, `snap` drží bajty
 * `snap_base` až `snap_base + snap.size() - 1` (rozsah výpisu a nejvýš 3 bajty
 * za ním, které může přečíst poslední instrukce); `label_at_addr` ukazuje
 * do `labels`.
 */
struct DasmWindowState {
    uint16_t range_from = 0x0000; /**< Pole From. */
    uint16_t range_to = 0x00FF;   /**< Pole To. */
    bool use_symdb = false;       /**< Štítek Symbols: návěští a jména z databáze symbolů. */
    bool use_cdl = false;         /**< Štítek Heatmap data: kód a data podle Memory Heatmap (CDL). */

    /* vypsaný výpis */
    bool listed = false;                              /**< Nějaký výpis je vypsaný. */
    st_DASM_LISTING_PARAMS shown = {0, 0, false, false}; /**< Volby, se kterými výpis vznikl. */
    std::vector<DasmRow> rows;                        /**< Řádky výpisu. */
    std::vector<dasm_label_t> labels;                 /**< Návěští výpisu. */
    std::unordered_map<uint16_t, int> label_at_addr;  /**< Adresa -> index do labels. */
    std::vector<uint8_t> snap;                        /**< Obsah paměti rozsahu v okamžiku výpisu. */
    uint32_t snap_base = 0;                           /**< Adresa prvního bajtu snap. */
    int n_auto = 0;                                   /**< Počet automatických návěští výpisu. */
    int n_sym = 0;                                    /**< Počet návěští z databáze symbolů. */
    int n_warn = 0;                                   /**< Počet návěští s varováním. */
    bool labels_full = false;                         /**< Výpis narazil na DASM_MAX_LABELS. */
    int label_col_chars = 1;                          /**< Počet znaků nejdelšího návěští s dvojtečkou (nejvýš DASM_LABEL_COL_CHARS + 1). */

    /* výběr a nabídka řádku */
    bool has_sel = false;       /**< Nějaký řádek je vybraný. */
    uint16_t sel_addr = 0;      /**< Adresa vybraného řádku. */
    bool ctx_request = false;   /**< Pravý klik: otevřít nabídku řádku v tomto snímku. */
    DasmRow ctx_row = {};       /**< Kopie řádku, ke kterému nabídka patří. */

    /* počet symbolů v rozsahu polí (bublina štítku Symbols) */
    int symdb_hits_in_range = 0;                         /**< Počet symbolů banky 0 v rozsahu polí. */
    unsigned symdb_hits_cached_version = (unsigned)~0u;  /**< Verze sym_db, pro kterou počet platí. */
    uint16_t symdb_hits_from = 0, symdb_hits_to = 0;     /**< Rozsah, pro který počet platí. */

    /* stavový řádek */
    char status[DASM_STATUS_LEN] = "";   /**< Výsledek poslední akce; prázdný = ukázat počty. */
    en_UI_STATUS status_tone = UI_STATUS_IDLE; /**< Barva výsledku. */

    /* modál uložení */
    dasm_dialect_t save_dialect = DASM_DIALECT_SJASMPLUS; /**< Dialekt exportu (uložení i schránka). */
    bool save_include_org = true;    /**< Direktiva ORG na začátku. */
    bool save_include_bytes = true;  /**< Bajty instrukce v komentáři. */
    bool save_uppercase = false;     /**< Instrukce velkými písmeny. */
    char save_path[512] = "disasm.asm"; /**< Cesta souboru. */
    char save_path_confirmed[512] = ""; /**< Cesta, jejíž přepsání už potvrdil souborový dialog. */
    char save_error[DASM_STATUS_LEN] = ""; /**< Chyba posledního uložení (patička modálu). */
    bool save_request_open = false;  /**< Otevřít modál uložení v příštím snímku. */
    bool confirm_overwrite = false;  /**< Dotaz na přepsání existujícího souboru je otevřený. */

    /* zrcadlo pro konfiguraci ([DASM_WINDOW]); typy podle cfgfile */
    unsigned persist_range_from = 0u;
    unsigned persist_range_to = 0xFFu;
    unsigned persist_use_symdb = 0u;
    unsigned persist_use_cdl = 0u;
    unsigned persist_dialect = (unsigned)DASM_DIALECT_SJASMPLUS;
    unsigned persist_include_org = 1u;
    unsigned persist_include_bytes = 1u;
    unsigned persist_uppercase = 0u;
    char *persist_save_path = NULL;  /**< Ukazatel pro cfgelement_bind() (TEXT). */
};

static DasmWindowState s_state;

/** @brief [test] Náhradní čtení paměti; NULL = paměť CPU. */
static dasm_window_read_fn s_test_reader = NULL;
/** @brief [test] Byl v posledním snímku vidět pruh upozornění? */
static bool s_test_notice = false;
/** @brief [test] Byl v posledním snímku otevřený modál uložení? */
static bool s_test_save_open = false;


/**
 * @brief Čte bajt z aktuálního mapování CPU (nebo z náhradní čtecí funkce testu).
 * @param addr      Adresa.
 * @param user_data Nepoužito.
 * @return Bajt.
 */
static uint8_t dasm_read_live(uint16_t addr, void *user_data)
{
    (void)user_data;
    if (s_test_reader) return s_test_reader(addr, NULL);
    return debugger_memory_read_byte(addr);
}


/**
 * @brief Čte bajt z obsahu paměti uloženého při výpisu; mimo něj z paměti CPU.
 *
 * Export a návěští výpisu tak vidí tytéž bajty jako tabulka, i když se
 * paměť od výpisu změnila.
 *
 * @param addr      Adresa.
 * @param user_data Nepoužito.
 * @return Bajt.
 */
static uint8_t dasm_read_snap(uint16_t addr, void *user_data)
{
    (void)user_data;
    const uint32_t a = addr;
    if (a >= s_state.snap_base && a - s_state.snap_base < s_state.snap.size()) return s_state.snap[a - s_state.snap_base];
    return dasm_read_live(addr, NULL);
}


/**
 * @brief Jméno dialektu exportu (nepřekládá se, je to jméno assembleru).
 * @param d Dialekt.
 * @return Statický řetězec.
 */
static const char *dialect_name_str(dasm_dialect_t d)
{
    switch (d) {
        case DASM_DIALECT_PASMO: return "pasmo";
        case DASM_DIALECT_SJASMPLUS: return "sjasmplus";
        case DASM_DIALECT_SDCC_ASZ80: return "sdcc-asz80";
        default: return "?";
    }
}


/**
 * @brief Popis režimu Memory Heatmap pro stavový řádek.
 * @param m Režim.
 * @return Přeložený text.
 */
static const char *mhmap_mode_name(en_DEBUGGER_MHMAP_MODE m)
{
    switch (m) {
        case DEBUGGER_MHMAP_MODE_OFF: return _("off (no data)");
        case DEBUGGER_MHMAP_MODE_WITH_WINDOW: return _("with window");
        case DEBUGGER_MHMAP_MODE_ALWAYS: return _("always");
        default: return "?";
    }
}


/**
 * @brief Barva návěští podle typu a původu.
 *
 * Podprogram akcentem, skok zeleně, data jantarově, varování červeně;
 * jméno z databáze symbolů hlavní barvou (varování zůstává červené).
 *
 * @param lbl Návěští.
 * @return Token barvy (UI_COL_*).
 */
static unsigned label_color_for(const dasm_label_t &lbl)
{
    if (lbl.type == DASM_LABEL_WARN) return UI_COL_RED_TEXT;
    if (lbl.from_symdb) return UI_COL_TEXT;
    switch (lbl.type) {
        case DASM_LABEL_SUBROUTINE: return UI_COL_ACCENT_TEXT;
        case DASM_LABEL_JUMP: return UI_COL_GREEN_TEXT;
        case DASM_LABEL_DATA: return UI_COL_AMBER;
        default: return UI_COL_TEXT_SECONDARY;
    }
}


/**
 * @brief Nastaví text stavového řádku (výsledek akce).
 * @param tone Barva.
 * @param fmt  Formát (printf); NULL = vymazat.
 */
static void dasm_set_status(en_UI_STATUS tone, const char *fmt, ...)
{
    s_state.status_tone = tone;
    if (!fmt) {
        s_state.status[0] = '\0';
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s_state.status, sizeof(s_state.status), fmt, ap);
    va_end(ap);
}


/**
 * @brief Přepočítá počet symbolů banky 0 v rozsahu polí, když se rozsah nebo databáze symbolů změnily.
 */
static void recount_symdb_hits_in_range(void)
{
    if (s_state.symdb_hits_cached_version == sym_db_get_version() && s_state.symdb_hits_from == s_state.range_from &&
        s_state.symdb_hits_to == s_state.range_to)
        return;
    int count = 0;
    const size_t n = sym_db_count();
    for (size_t i = 0; i < n; i++) {
        const st_SYMBOL *s = sym_db_get_by_index(i);
        /* jen pohled CPU (banka 0), stejný filtr jako symdb_bridge */
        if (!s || s->bank_id != 0) continue;
        const uint16_t a = (uint16_t)(s->addr & 0xFFFFu);
        if (a >= s_state.range_from && a <= s_state.range_to) count++;
    }
    s_state.symdb_hits_in_range = count;
    s_state.symdb_hits_cached_version = sym_db_get_version();
    s_state.symdb_hits_from = s_state.range_from;
    s_state.symdb_hits_to = s_state.range_to;
}


/**
 * @brief Současné volby polí okna.
 * @return Volby.
 */
static st_DASM_LISTING_PARAMS dasm_fields(void)
{
    st_DASM_LISTING_PARAMS p;
    p.from = s_state.range_from;
    p.to = s_state.range_to;
    p.use_symdb = s_state.use_symdb;
    p.use_cdl = s_state.use_cdl;
    return p;
}


/**
 * @brief Vypíše rozsah z polí From a To s volbami štítků.
 *
 * Postup: uloží obsah paměti rozsahu (a 3 bajty za ním), najde návěští
 * (dasm_export_collect_labels(); databáze symbolů jen se štítkem Symbols,
 * Memory Heatmap jen se štítkem Heatmap data), postaví z nich tabulku
 * symbolů pro náhradu cílů jmény a projde rozsah instrukci po instrukci.
 * Vše čte z uloženého obsahu, takže tabulka, návěští i pozdější export
 * odpovídají jednomu okamžiku.
 *
 * Při From > To výpis nevznikne: stávající výpis zůstane a stavový řádek
 * ohlásí chybu.
 *
 * @return true = výpis vznikl.
 * @post Při úspěchu `listed` == true, `shown` == volby polí, výsledek
 *       poslední akce je smazaný (nebo varuje před plným počtem návěští);
 *       výběr zůstane, je-li jeho adresa ve výpisu.
 */
static bool dasm_window_run(void)
{
    if (s_state.range_to < s_state.range_from) {
        dasm_set_status(UI_STATUS_ERROR, _("The range is invalid: From 0x%04X is greater than To 0x%04X."), s_state.range_from,
                        s_state.range_to);
        return false;
    }
    s_state.rows.clear();
    s_state.labels.clear();
    s_state.label_at_addr.clear();

    /* obsah paměti: rozsah a nejvýš 3 bajty za ním (instrukce na konci rozsahu) */
    const uint32_t from = s_state.range_from;
    uint32_t end = (uint32_t)s_state.range_to + 3u;
    if (end > 0xFFFFu) end = 0xFFFFu;
    s_state.snap_base = from;
    s_state.snap.resize(end - from + 1u);
    for (uint32_t a = from; a <= end; a++) s_state.snap[a - from] = dasm_read_live((uint16_t)a, NULL);

    const z80_symtab_t *symdb_param = s_state.use_symdb ? symdb_bridge_get_symtab() : NULL;
    /* pohled na CDL je kopie (vlastní ji tato funkce, uvolní se na konci) */
    mhmap_view_t *cdl_param = s_state.use_cdl ? mhmap_view_create_for_range(s_state.range_from, s_state.range_to) : NULL;

    s_state.labels.resize(DASM_MAX_LABELS);
    int n_lbl = dasm_export_collect_labels(s_state.range_from, s_state.range_to, dasm_read_snap, NULL, symdb_param, cdl_param,
                                           s_state.labels.data(), (int)s_state.labels.size());
    if (n_lbl < 0) n_lbl = 0;
    s_state.labels.resize((size_t)n_lbl);
    s_state.labels_full = (n_lbl >= DASM_MAX_LABELS);

    s_state.n_auto = s_state.n_sym = s_state.n_warn = 0;
    size_t longest = 0;
    for (int i = 0; i < n_lbl; i++) {
        const dasm_label_t &lbl = s_state.labels[(size_t)i];
        s_state.label_at_addr[lbl.addr] = i;
        if (lbl.from_symdb) s_state.n_sym++;
        else if (lbl.type == DASM_LABEL_WARN) s_state.n_warn++;
        else s_state.n_auto++;
        const size_t len = strlen(lbl.name);
        if (len > longest) longest = len;
    }
    if (longest > DASM_LABEL_COL_CHARS) longest = DASM_LABEL_COL_CHARS;
    /* šířku sloupce Label spočítá až kreslení (výpis smí vzniknout i mimo snímek ImGui) */
    s_state.label_col_chars = (int)longest + 1;

    /* tabulka symbolů z návěští: cíle instrukcí se nahradí jmény */
    z80_symtab_t *local_symtab = z80_symtab_create();
    if (local_symtab != NULL) {
        for (const auto &lbl : s_state.labels) z80_symtab_add(local_symtab, lbl.addr, lbl.name);
    }
    z80_dasm_format_t fmt;
    z80_dasm_format_default(&fmt);

    uint32_t addr = s_state.range_from;
    const uint32_t last = s_state.range_to;
    while (addr <= last && s_state.rows.size() < DASM_MAX_ROWS) {
        z80_dasm_inst_t inst;
        const int len = z80_dasm(&inst, dasm_read_snap, NULL, (uint16_t)addr);
        if (len <= 0) break;
        DasmRow r;
        r.addr = (uint16_t)addr;
        r.target_addr = z80_dasm_target_addr(&inst);
        r.num_bytes = (uint8_t)((len > 4) ? 4 : len);
        for (int i = 0; i < r.num_bytes; i++) r.bytes[i] = dasm_read_snap((uint16_t)(addr + (uint32_t)i), NULL);
        /* bez tabulky symbolů (alokace selhala) jde text bez náhrady jmény */
        z80_dasm_to_str_sym(r.mnemonic, sizeof r.mnemonic, &inst, &fmt, local_symtab);
        s_state.rows.push_back(r);
        if (addr + (uint32_t)len > 0xFFFFu) break;
        addr += (uint32_t)len;
    }
    z80_symtab_destroy(local_symtab);
    if (cdl_param != NULL) mhmap_view_destroy(cdl_param);

    s_state.listed = true;
    s_state.shown = dasm_fields();
    if (s_state.has_sel) {
        bool found = false;
        for (const DasmRow &r : s_state.rows) {
            if (r.addr == s_state.sel_addr) {
                found = true;
                break;
            }
        }
        s_state.has_sel = found;
    }
    if (s_state.labels_full) dasm_set_status(UI_STATUS_WARN, _("Only the first %d labels are used; narrow the range."), DASM_MAX_LABELS);
    else dasm_set_status(UI_STATUS_IDLE, NULL);
    return true;
}


/**
 * @brief Volby exportu ze stavu okna.
 * @return Volby pro dasm_export_write() a dasm_export_to_string().
 */
static dasm_export_opts_t build_export_opts(void)
{
    dasm_export_opts_t opts;
    opts.dialect = s_state.save_dialect;
    opts.include_org = s_state.save_include_org;
    opts.include_bytes_comment = s_state.save_include_bytes;
    opts.generate_equ_for_syms = false; /* V1 nepoužívá */
    opts.uppercase_mnemonics = s_state.save_uppercase;
    return opts;
}


/**
 * @brief Text výsledku exportu.
 * @param rc      Návratová hodnota dasm_export_write() nebo dasm_export_to_string().
 * @param path    Cesta souboru; NULL = export do schránky.
 * @param[out] out  Text.
 * @param out_size  Velikost výstupu.
 * @return Barva výsledku (UI_STATUS_OK nebo UI_STATUS_ERROR).
 */
static en_UI_STATUS export_result_text(int rc, const char *path, char *out, size_t out_size)
{
    switch (rc) {
        case DASM_EXPORT_OK:
            if (path) snprintf(out, out_size, _("Disassembly saved to %s"), path);
            else snprintf(out, out_size, "%s", _("Disassembly copied to clipboard"));
            return UI_STATUS_OK;
        case DASM_EXPORT_ERR_OPEN_FAIL:
            snprintf(out, out_size, _("Cannot open file - check path and permissions: %s"), path ? path : "");
            break;
        case DASM_EXPORT_ERR_WRITE_FAIL:
            snprintf(out, out_size, _("Write failed - disk full or I/O error: %s"), path ? path : "");
            break;
        case DASM_EXPORT_ERR_INVALID_RANGE:
            snprintf(out, out_size, "%s", _("Invalid range (From > To)"));
            break;
        case DASM_EXPORT_ERR_UNSUPPORTED_DIALECT:
            snprintf(out, out_size, "%s", _("Selected dialect not supported"));
            break;
        case DASM_EXPORT_ERR_OUT_OF_MEMORY:
            snprintf(out, out_size, "%s", _("Out of memory during export"));
            break;
        default:
            snprintf(out, out_size, _("Unknown error during export (rc=%d)"), rc);
            break;
    }
    return UI_STATUS_ERROR;
}


/**
 * @brief Copy: vypsaný výpis v dialektu exportu do schránky; výsledek do stavového řádku.
 * @pre `listed` == true (jinak nic).
 */
static void dasm_window_copy_clipboard(void)
{
    if (!s_state.listed) return;
    dasm_export_opts_t opts = build_export_opts();
    char *out = NULL;
    const int rc = dasm_export_to_string(s_state.shown.from, s_state.shown.to, dasm_read_snap, NULL, s_state.labels.data(),
                                         (int)s_state.labels.size(), &opts, &out);
    if (rc == DASM_EXPORT_OK && out != NULL) ImGui::SetClipboardText(out);
    free(out);
    char msg[DASM_STATUS_LEN];
    const en_UI_STATUS tone = export_result_text(rc, NULL, msg, sizeof(msg));
    dasm_set_status(tone, "%s", msg);
}


/**
 * @brief Uloží vypsaný výpis do s_state.save_path; výsledek do stavového řádku a při chybě do patičky modálu.
 * @return true = uloženo.
 * @pre `listed` == true; přípona cesty už je doplněná.
 */
static bool dasm_write_file(void)
{
    dasm_export_opts_t opts = build_export_opts();
    const int rc = dasm_export_write(s_state.save_path, s_state.shown.from, s_state.shown.to, dasm_read_snap, NULL, s_state.labels.data(),
                                     (int)s_state.labels.size(), &opts);
    char msg[DASM_STATUS_LEN];
    const en_UI_STATUS tone = export_result_text(rc, s_state.save_path, msg, sizeof(msg));
    dasm_set_status(tone, "%s", msg);
    if (rc == DASM_EXPORT_OK) {
        s_state.save_error[0] = '\0';
        return true;
    }
    snprintf(s_state.save_error, sizeof(s_state.save_error), "%s", msg);
    return false;
}


/**
 * @brief Výchozí přípona souboru pro dialekt: ".s" pro sdcc-asz80, jinak ".asm".
 * @param d Dialekt.
 * @return Statický řetězec.
 */
static const char *default_extension_for(dasm_dialect_t d)
{
    return (d == DASM_DIALECT_SDCC_ASZ80) ? ".s" : ".asm";
}


/**
 * @brief Otevře souborový dialog pro cestu uložení (s dotazem na přepsání existujícího souboru).
 */
static void open_save_browser(void)
{
    IGFD::FileDialogConfig cfg;
    cfg.path = ".";
    cfg.countSelectionMax = 1;
    cfg.flags = ImGuiFileDialogFlags_Modal | ImGuiFileDialogFlags_DontShowHiddenFiles | ImGuiFileDialogFlags_ShowDevicesButton |
                ImGuiFileDialogFlags_ConfirmOverwrite;
    cfg.fileName = (s_state.save_dialect == DASM_DIALECT_SDCC_ASZ80) ? "disasm.s" : "disasm.asm";
    imgui_filechooser_prepare_config(BASEUI_FCHOOSER_CAT_DBG_EXPORT, cfg);
    ImGuiFileDialog::Instance()->OpenDialog(DASM_FD_SAVE, _("Save Disassembly As..."),
                                            (s_state.save_dialect == DASM_DIALECT_SDCC_ASZ80) ? ".s,.txt,.*" : ".asm,.txt,.*", cfg);
}


/**
 * @brief Požádá o otevření modálu uložení (jen s vypsaným výpisem).
 */
static void dasm_request_save(void)
{
    if (s_state.listed) s_state.save_request_open = true;
}


/* ================================================================
 * Části okna
 * ================================================================ */

/**
 * @brief Nabídky okna: File (Save..., Copy to Clipboard) a View (Heatmap..., Browse Symbols...).
 */
static void render_menubar(void)
{
    if (!ui_tool_menubar_begin()) return;
    if (ImGui::BeginMenu(_L("File##dasm_menu_file"))) {
        if (ImGui::MenuItem(_L("Save...##dasm_menu_save"), ui_shortcut_text("Ctrl+S").c_str(), false, s_state.listed)) dasm_request_save();
        if (ImGui::MenuItem(_L("Copy to Clipboard##dasm_menu_copy"), NULL, false, s_state.listed)) dasm_window_copy_clipboard();
        ImGui::EndMenu();
    }
    ui_test_mark("dasm.menu_file");
    if (ImGui::BeginMenu(_L("View##dasm_menu_view"))) {
        if (ImGui::MenuItem(_L("Heatmap...##dasm_menu_heatmap"))) g_gui->showMemoryHeatmapWindow = true;
        if (ImGui::MenuItem(_L("Browse Symbols...##dasm_menu_symbols"))) g_gui->showSymbolsWindow = true;
        ImGui::EndMenu();
    }
    ui_test_mark("dasm.menu_view");
    ui_tool_menubar_end();
}


/**
 * @brief Nástrojová lišta: From, To, Disassemble, štítky Symbols a Heatmap data; vpravo Copy a Save...
 *
 * Pole a štítky mění jen volby pro příští výpis; vypsaný výpis zůstane,
 * dokud uživatel nestiskne Disassemble (pruh upozornění pod lištou ukáže,
 * že se pole změnila). Copy a Save... jsou zakázané, dokud není nic vypsáno.
 */
static void render_toolbar(void)
{
    recount_symdb_hits_in_range();
    ui_toolbar_begin("dasm_toolbar");
    ui_toolbar_text(_("From"));
    ui_toolbar_item();
    unsigned v = s_state.range_from;
    if (ui_hex_field_prefixed("##dasm_from", &v, 4)) s_state.range_from = (uint16_t)v;
    ui_tooltip(_("First address of the range (hex)."));
    ui_test_mark("dasm.from");
    ui_toolbar_text(_("To"));
    ui_toolbar_item();
    v = s_state.range_to;
    if (ui_hex_field_prefixed("##dasm_to", &v, 4)) s_state.range_to = (uint16_t)v;
    ui_tooltip(_("Last address of the range, included (hex)."));
    ui_test_mark("dasm.to");
    ui_toolbar_item();
    if (ui_button_icon(_L("Disassemble##dasm_run"), ICON_LC_PLAY, UI_BUTTON_PRIMARY, 0.0f)) dasm_window_run();
    ui_tooltip(_("Disassemble the range From - To (F5)."));
    ui_test_mark("dasm.run");

    ui_toolbar_item();
    const char *chips[2] = {_("Symbols"), _("Heatmap data")};
    bool states[2] = {s_state.use_symdb, s_state.use_cdl};
    if (ui_toggle_chips("dasm_sources", chips, states, 2)) {
        s_state.use_symdb = states[0];
        s_state.use_cdl = states[1];
    }
    char tip[512];
    snprintf(tip, sizeof(tip),
             _("Symbols: name labels and targets from the symbol database (symbols in the range: %d). Heatmap data: tell data from "
               "code by the Memory Heatmap. Both apply to the next Disassemble."),
             s_state.symdb_hits_in_range);
    ui_tooltip(tip);
    ui_test_mark("dasm.chips");

    ui_toolbar_right();
    if (ui_toolbar_button(_L("Copy##dasm_copy"), ICON_LC_COPY, s_state.listed,
                          s_state.listed ? _("Copy the listing shown, in the assembler dialect of Save..., to the clipboard.")
                                         : _("Disassemble a range first.")))
        dasm_window_copy_clipboard();
    ui_test_mark("dasm.copy");
    if (ui_toolbar_button(_L("Save...##dasm_save"), ICON_LC_DOWNLOAD, s_state.listed,
                          s_state.listed ? _("Save the listing shown as assembler source (Ctrl+S).") : _("Disassemble a range first.")))
        dasm_request_save();
    ui_test_mark("dasm.save");
    ui_toolbar_end();
}


/**
 * @brief Pruh upozornění, když pole neodpovídají vypsanému výpisu; Refresh vypíše rozsah z polí.
 */
static void render_notice(void)
{
    s_test_notice = false;
    if (!s_state.listed) return;
    const st_DASM_LISTING_PARAMS fields = dasm_fields();
    const unsigned changed = dasm_listing_changes(&s_state.shown, &fields);
    if (changed == DASM_CHANGED_NONE) return;
    char text[256];
    if (changed & DASM_CHANGED_RANGE)
        snprintf(text, sizeof(text), _("The range changed. The listing below still shows 0x%04X-0x%04X."), s_state.shown.from, s_state.shown.to);
    else
        snprintf(text, sizeof(text), "%s", _("The Symbols or Heatmap data choice changed. The listing below was made with the previous choice."));
    s_test_notice = true;
    if (ui_notice_bar("dasm_notice", text, _L("Refresh##dasm_refresh"), ICON_LC_REFRESH_CW)) dasm_window_run();
}


/**
 * @brief Kontextová nabídka řádku, kreslená mimo řádek nad kopií řádku z okamžiku pravého kliku.
 *
 * Položky beze změny: Set as PC, Set Breakpoint, Copy address, Copy
 * mnemonic a u instrukce se statickým cílem Focus to target (rozsah cíl až
 * cíl + 0xFF a nový výpis). Schránka dostane adresu bez předpony jako dřív.
 *
 * @pre Uvnitř okna, po tabulce, každý snímek na stejné úrovni zásobníku ID.
 */
static void render_row_context(void)
{
    if (s_state.ctx_request) {
        ImGui::OpenPopup("##dasm_row_ctx");
        s_state.ctx_request = false;
    }
    if (!ImGui::BeginPopup("##dasm_row_ctx")) return;
    const DasmRow r = s_state.ctx_row;
    if (ImGui::MenuItem(_L("Set as PC###ctx_setpc"))) dbg_ui_set_reg((uint8_t)Z80_REG_PC, r.addr);
    if (ImGui::MenuItem(_L("Set Breakpoint###ctx_setbp"))) dbg_ui_bp_add(r.addr, NULL);
    ImGui::Separator();
    if (ImGui::MenuItem(_L("Copy address###ctx_copyaddr"))) {
        char buf[8];
        snprintf(buf, sizeof buf, "%04X", r.addr);
        ImGui::SetClipboardText(buf);
    }
    if (ImGui::MenuItem(_L("Copy mnemonic###ctx_copymnem"))) ImGui::SetClipboardText(r.mnemonic);
    /* 0xFFFF z z80_dasm_target_addr() = instrukce bez statického cíle */
    if (r.target_addr != (uint16_t)0xFFFFu) {
        ImGui::Separator();
        char label[96];
        snprintf(label, sizeof label, "%s 0x%04X###ctx_focus", _("Focus to target"), r.target_addr);
        if (ImGui::MenuItem(label)) {
            uint32_t hi = (uint32_t)r.target_addr + 0xFFu;
            if (hi > 0xFFFFu) hi = 0xFFFFu;
            s_state.range_from = r.target_addr;
            s_state.range_to = (uint16_t)hi;
            dasm_window_run();
        }
    }
    ImGui::EndPopup();
}


/**
 * @brief Tabulka výpisu (jen viditelné řádky přes clipper) nebo prázdný stav.
 *
 * Klik vybere řádek (podle adresy), pravý klik vybere a otevře nabídku.
 */
static void render_listing(void)
{
    if (!s_state.listed) {
        if (ui_empty_state_ex(ICON_LC_FILE_CODE, _("Nothing disassembled yet"),
                              _("Enter the first and the last address in From and To and press Disassemble (F5)."),
                              _L("Disassemble##dasm_empty_run"), ICON_LC_PLAY))
            dasm_window_run();
        ui_test_mark("dasm.empty_run");
        return;
    }

    if (!ui_tool_table_begin("##dasm_listing_v2", 4, ImGuiTableFlags_BordersInnerV)) return;
    float w_addr, w_bytes, w_label;
    {
        UiMonoFontScope mono;
        w_addr = ceilf(ImGui::CalcTextSize("FFFF").x);
        w_bytes = ceilf(ImGui::CalcTextSize("FF FF FF FF").x);
        /* nejdelší návěští výpisu s dvojtečkou (neproporcionální písmo: šířka znaku je stejná) */
        w_label = ceilf(ImGui::CalcTextSize("W").x * (float)s_state.label_col_chars);
    }
    /* záhlaví se kreslí verzálkami malým písmem; sloupec musí být aspoň tak široký */
    auto header_w = [](const char *name) {
        char shown[64], upper[64];
        snprintf(shown, sizeof(shown), "%.*s", (int)(ImGui::FindRenderedTextEnd(name) - name), name);
        ui_text_upper(upper, sizeof(upper), shown);
        ImGui::PushFont(NULL, UI_FONT_SMALL);
        const float w = ceilf(ImGui::CalcTextSize(upper).x);
        ImGui::PopFont();
        return w;
    };
    const char *col_addr = _L("Address##dasm_col_addr");
    const char *col_bytes = _L("Bytes##dasm_col_bytes");
    const char *col_label = _L("Label##dasm_col_label");
    const float h_addr = header_w(col_addr), h_bytes = header_w(col_bytes), h_label = header_w(col_label);
    ImGui::TableSetupColumn(col_addr, ImGuiTableColumnFlags_WidthFixed, w_addr > h_addr ? w_addr : h_addr);
    ImGui::TableSetupColumn(col_bytes, ImGuiTableColumnFlags_WidthFixed, w_bytes > h_bytes ? w_bytes : h_bytes);
    ImGui::TableSetupColumn(col_label, ImGuiTableColumnFlags_WidthFixed, w_label > h_label ? w_label : h_label);
    ImGui::TableSetupColumn(_L("Instruction##dasm_col_instr"), ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ui_tool_table_headers();

    ImGuiListClipper clip;
    clip.Begin((int)s_state.rows.size(), ui_px(UI_TOOL_ROW_H));
    bool first = true;
    while (clip.Step()) {
        for (int i = clip.DisplayStart; i < clip.DisplayEnd; i++) {
            const DasmRow &r = s_state.rows[(size_t)i];
            const bool selected = s_state.has_sel && s_state.sel_addr == r.addr;
            ui_tool_table_row(selected);
            ImGui::PushID(i);
            const ImVec2 pos = ImGui::GetCursorScreenPos();
            ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
            if (ImGui::Selectable("##row", selected, UI_TOOL_ROW_SELECTABLE_FLAGS | ImGuiSelectableFlags_AllowOverlap,
                                  ImVec2(0.0f, ui_px(UI_TOOL_ROW_H)))) {
                s_state.has_sel = true;
                s_state.sel_addr = r.addr;
            }
            ImGui::PopStyleColor();
            if (first && ImGui::GetItemRectMin().y >= ImGui::GetCurrentWindow()->ClipRect.Min.y) {
                ui_test_mark("dasm.row0");
                first = false;
            }
            if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {
                s_state.has_sel = true;
                s_state.sel_addr = r.addr;
                s_state.ctx_row = r;
                s_state.ctx_request = true;
            }
            ImGui::SetCursorScreenPos(pos);

            char buf[24];
            snprintf(buf, sizeof(buf), "%04X", r.addr);
            ui_tool_cell_static(buf, UI_COL_TEXT_SECONDARY, true, false);
            ImGui::TableSetColumnIndex(1);
            int bp = 0;
            buf[0] = '\0';
            for (int b = 0; b < r.num_bytes && bp < (int)sizeof(buf) - 4; b++)
                bp += snprintf(buf + bp, sizeof(buf) - (size_t)bp, (b == 0) ? "%02X" : " %02X", r.bytes[b]);
            ui_tool_cell_static(buf, UI_COL_TEXT_SECONDARY, true, false);
            ImGui::TableSetColumnIndex(2);
            auto it = s_state.label_at_addr.find(r.addr);
            if (it != s_state.label_at_addr.end()) {
                const dasm_label_t &lbl = s_state.labels[(size_t)it->second];
                char name[40];
                snprintf(name, sizeof(name), "%s:", lbl.name);
                ui_tool_cell_static(name, label_color_for(lbl), true, false);
            }
            ImGui::TableSetColumnIndex(3);
            ui_tool_cell_static(r.mnemonic, UI_COL_TEXT, true, false);
            ImGui::PopID();
        }
    }
    ui_tool_table_end();
}


/**
 * @brief Stavový řádek: vlevo výsledek poslední akce nebo počty výpisu, vpravo banka, vypsaný rozsah a dialekt exportu.
 *
 * Počty jsou jantarové, když má výpis návěští s varováním nebo když je
 * zapnutý štítek Heatmap data a Memory Heatmap nesbírá data. Mají tvar
 * "Popisek: N" ("Warnings: 1"): tvar s podstatným jménem za číslem by
 * bez množného čísla (ngettext()) u jedničky zněl špatně.
 */
static void render_statusline(void)
{
    char left[DASM_STATUS_LEN];
    en_UI_STATUS tone = s_state.status_tone;
    const bool mhmap_off = (g_debugger.mhmap_mode == DEBUGGER_MHMAP_MODE_OFF);
    std::string l;
    char part[160];
    if (s_state.status[0]) {
        l = s_state.status;
    } else if (s_state.listed) {
        snprintf(part, sizeof(part), _("Instructions: %zu"), s_state.rows.size());
        l = part;
        snprintf(part, sizeof(part), _("Automatic labels: %d"), s_state.n_auto);
        l += "   ";
        l += part;
        if (s_state.shown.use_symdb) {
            snprintf(part, sizeof(part), _("Symbols: %d"), s_state.n_sym);
            l += "   ";
            l += part;
        }
        snprintf(part, sizeof(part), _("Warnings: %d"), s_state.n_warn);
        l += "   ";
        l += part;
        tone = (s_state.n_warn > 0) ? UI_STATUS_WARN : UI_STATUS_IDLE;
        if (s_state.use_cdl && mhmap_off) {
            snprintf(part, sizeof(part), "%s %s", _("Heatmap data:"), mhmap_mode_name(g_debugger.mhmap_mode));
            l += "   ";
            l += part;
            tone = UI_STATUS_WARN;
        }
    }
    g_strlcpy(left, l.c_str(), sizeof(left));

    std::string r = _("Bank: CPU");
    if (s_state.listed) {
        snprintf(part, sizeof(part), "0x%04X-0x%04X", s_state.shown.from, s_state.shown.to);
        r += "   ";
        r += part;
    }
    if (s_state.use_cdl && !mhmap_off) {
        snprintf(part, sizeof(part), "%s %s", _("Heatmap:"), mhmap_mode_name(g_debugger.mhmap_mode));
        r += "   ";
        r += part;
    }
    snprintf(part, sizeof(part), _("Export: %s"), dialect_name_str(s_state.save_dialect));
    r += "   ";
    r += part;
    ui_statusline_tone(left, tone, r.c_str());
}


/**
 * @brief Modál "Save Disassembly": dialekt, volby, cesta s Browse..., Cancel a Save.
 *
 * Save doplní příponu podle dialektu jen jménu bez přípony
 * (dasm_path_default_ext()) a uloží vypsaný výpis. Existující soubor, jehož
 * přepsání nepotvrdil souborový dialog, se nejdřív zeptá. Chyba zápisu
 * zůstane v patičce a modál zůstane otevřený. Enter uloží, Esc zavře (ne
 * když je otevřený souborový dialog nebo dotaz); klávesu, která modál
 * zavřela, nedostane okno pod ním.
 *
 * @pre Uvnitř okna na úrovni okna, každý snímek na stejné úrovni zásobníku ID.
 */
static void render_save_modal(void)
{
    char name[160];
    snprintf(name, sizeof(name), "%s###dasm_save_modal", _("Save Disassembly"));
    if (s_state.save_request_open) {
        ImGui::OpenPopup(name);
        s_state.save_request_open = false;
        s_state.save_error[0] = '\0';
    }
    s_test_save_open = false;
    ImGui::SetNextWindowPos(ImGui::GetWindowViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui_px(UI_WINDOW_PAD), ui_px(UI_WINDOW_PAD)));
    if (!ImGui::BeginPopupModal(name, NULL, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::PopStyleVar();
        return;
    }
    s_test_save_open = true;
    ui_layout_push();
    bool close = false;

    char info[192];
    snprintf(info, sizeof(info), _("Saves the listing shown: 0x%04X-0x%04X (instructions: %zu)."), s_state.shown.from, s_state.shown.to,
             s_state.rows.size());
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_TEXT_SECONDARY));
    ImGui::TextUnformatted(info);
    ImGui::PopStyleColor();
    ImGui::PopFont();

    const char *labels[3] = {_("Assembler"), _("Options"), _("File")};
    static const char *const dialects[3] = {"pasmo", "sjasmplus", "sdcc-asz80"};
    float control_w = ui_px(DASM_SAVE_PATH_W);
    const float seg_w = ui_segmented_fit_width(dialects, 3);
    if (seg_w > control_w) control_w = seg_w;
    ImGui::Dummy(ImVec2(ui_px(ui_form_fit_window_width(0.0f, labels, 3, control_w) - 2.0f * UI_WINDOW_PAD), 0.0f));
    ui_form_set_next_control_need(control_w);
    bool browse = false;
    if (ui_form_begin("dasm_save_form", labels, 3)) {
        ui_form_row(labels[0]);
        int d = (int)s_state.save_dialect;
        if (ui_segmented("##dasm_save_dialect", dialects, 3, &d)) s_state.save_dialect = (dasm_dialect_t)d;
        ui_tooltip(_("Assembler dialect of the saved file and of Copy."));
        ui_form_row(labels[1]);
        ui_checkbox(_L("Include ORG directive##dasm_save_opt_org"), &s_state.save_include_org);
        ui_form_row_nolabel();
        ui_checkbox(_L("Include bytes as comments##dasm_save_opt_bytes"), &s_state.save_include_bytes);
        ui_form_row_nolabel();
        ui_checkbox(_L("Uppercase mnemonics##dasm_save_opt_upper"), &s_state.save_uppercase);
        ui_form_row(labels[2]);
        if (ui_path_field("##dasm_save_path", s_state.save_path, sizeof(s_state.save_path), NULL, &browse)) s_state.save_error[0] = '\0';
        ui_test_mark("dasm.save_path");
        char hint[160];
        snprintf(hint, sizeof(hint), _("A name without an extension gets %s."), default_extension_for(s_state.save_dialect));
        ui_form_hint(hint);
        ui_form_end();
    }
    if (browse) open_save_browser();
    if (ui_file_dialog_display(DASM_FD_SAVE)) {
        ImGuiFileDialog *fd = ImGuiFileDialog::Instance();
        if (fd->IsOk()) {
            g_strlcpy(s_state.save_path, fd->GetFilePathName().c_str(), sizeof(s_state.save_path));
            /* dialog se na přepsání už zeptal */
            g_strlcpy(s_state.save_path_confirmed, s_state.save_path, sizeof(s_state.save_path_confirmed));
            s_state.save_error[0] = '\0';
        }
        fd->Close();
    }

    const char *cancel_lbl = _L("Cancel##dasm_save_cancel");
    const char *save_lbl = _L("Save##dasm_save_confirm");
    const char *buttons[2] = {cancel_lbl, save_lbl};
    ui_dialog_footer_begin_error(s_state.save_error, buttons, 2);
    if (ui_dialog_footer_button(cancel_lbl, UI_BUTTON_DEFAULT)) close = true;
    ui_test_mark("dasm.save_cancel");
    ImGui::BeginDisabled(s_state.save_path[0] == '\0');
    const bool save = ui_dialog_footer_button(save_lbl, UI_BUTTON_PRIMARY);
    ImGui::EndDisabled();
    ui_test_mark("dasm.save_confirm");
    ui_dialog_footer_end();

    if (save && !close) {
        (void)dasm_path_default_ext(s_state.save_path, sizeof(s_state.save_path), default_extension_for(s_state.save_dialect));
        if (g_file_test(s_state.save_path, G_FILE_TEST_EXISTS) && strcmp(s_state.save_path, s_state.save_path_confirmed) != 0)
            s_state.confirm_overwrite = true;
        else if (dasm_write_file())
            close = true;
    }
    char ask[700];
    snprintf(ask, sizeof(ask), _("The file %s already exists. Replace it?"), s_state.save_path);
    if (ui_confirm_modal("dasm_confirm_overwrite", &s_state.confirm_overwrite, _("Replace File?"), ask, _L("Replace##dasm_overwrite_yes"),
                         true) == 1) {
        if (dasm_write_file()) close = true;
    }

    if (!s_state.confirm_overwrite && ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::IsAnyItemActive() &&
        !ImGuiFileDialog::Instance()->IsOpened())
        close = true;
    ui_layout_pop();
    if (close) {
        /* Enter nebo Esc, které modál vyřídily, nesmí v tomto snímku dostat nikdo další */
        ui_modal_consume_keys();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    ImGui::PopStyleVar();
}

} /* namespace */


void dasm_window_render(void)
{
    if (!g_gui->showDisassemblerWindow) return;

    const st_UI_WINDOW_SPEC spec = {_("Disassembler###dasm_window"), "dasm_window", DASM_WIN_W, DASM_WIN_H, DASM_WIN_MIN_W, DASM_WIN_MIN_H,
                                    ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_MenuBar, UI_WINDOW_PLACE_NONE, UI_WINDOW_KIND_TOOL};
    if (ui_window_begin(&spec, &g_gui->showDisassemblerWindow)) {
        /* zkratky jen při fokusu okna (Ctrl+S mimo okno nic nedělá); modál a nabídky mají fokus samy */
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows | ImGuiFocusedFlags_NoPopupHierarchy)) {
            if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_S, ImGuiInputFlags_None)) dasm_request_save();
            if (ImGui::Shortcut(ImGuiKey_F5, ImGuiInputFlags_None)) dasm_window_run();
        }

        render_menubar();
        render_toolbar();
        render_notice();
        if (ImGui::BeginChild("##dasm_body", ImVec2(0.0f, -ui_statusline_height()))) {
            render_listing();
            render_row_context();
        }
        ImGui::EndChild();
        render_statusline();
        render_save_modal();
    }
    ui_window_end();
}


/* =========================================================================
 *  Konfigurace (mz<arch>emu.ini, sekce [DASM_WINDOW])
 * ========================================================================= */

/**
 * @brief Zkopíruje stav okna do zrcadla pro konfiguraci (volá se před zápisem INI).
 *
 * Typy okna (uint16_t, bool, dasm_dialect_t) se převádějí na typy cfgfile;
 * cestu nese nová kopie řetězce (starou uvolní tato funkce).
 */
static void capture_persist(void)
{
    s_state.persist_range_from = (unsigned)s_state.range_from;
    s_state.persist_range_to = (unsigned)s_state.range_to;
    s_state.persist_use_symdb = s_state.use_symdb ? 1u : 0u;
    s_state.persist_use_cdl = s_state.use_cdl ? 1u : 0u;
    s_state.persist_dialect = (unsigned)s_state.save_dialect;
    s_state.persist_include_org = s_state.save_include_org ? 1u : 0u;
    s_state.persist_include_bytes = s_state.save_include_bytes ? 1u : 0u;
    s_state.persist_uppercase = s_state.save_uppercase ? 1u : 0u;
    if (s_state.persist_save_path) free(s_state.persist_save_path);
    s_state.persist_save_path = strdup(s_state.save_path);
}


/**
 * @brief Zkopíruje zrcadlo konfigurace do stavu okna (po načtení INI).
 *
 * Neznámý dialekt se nahradí sjasmplus. Výpis se nevytváří.
 */
static void apply_persisted(void)
{
    s_state.range_from = (uint16_t)(s_state.persist_range_from & 0xFFFFu);
    s_state.range_to = (uint16_t)(s_state.persist_range_to & 0xFFFFu);
    s_state.use_symdb = (s_state.persist_use_symdb != 0u);
    s_state.use_cdl = (s_state.persist_use_cdl != 0u);
    if (s_state.persist_dialect <= (unsigned)DASM_DIALECT_SDCC_ASZ80) s_state.save_dialect = (dasm_dialect_t)s_state.persist_dialect;
    else s_state.save_dialect = DASM_DIALECT_SJASMPLUS;
    s_state.save_include_org = (s_state.persist_include_org != 0u);
    s_state.save_include_bytes = (s_state.persist_include_bytes != 0u);
    s_state.save_uppercase = (s_state.persist_uppercase != 0u);
    if (s_state.persist_save_path && s_state.persist_save_path[0]) g_strlcpy(s_state.save_path, s_state.persist_save_path, sizeof s_state.save_path);
    s_state.symdb_hits_cached_version = (unsigned)~0u;
}


/**
 * @brief Obsluha uložení modulu konfigurace: před zápisem INI zkopíruje stav okna do zrcadla.
 * @param m    Modul (nepoužito).
 * @param data Nepoužito.
 */
static void cfg_save_cb(void *m, void *data)
{
    (void)m;
    (void)data;
    capture_persist();
}


extern "C" void dasm_window_register_persistence(void *cmod_void)
{
    if (!cmod_void) return;
    st_CFGMODULE *cmod = (st_CFGMODULE *)cmod_void;
    st_CFGELEMENT *elm;

    elm = cfgmodule_register_new_element(cmod, (char *)"range_from", CFGENTYPE_UNSIGNED, 0u, 0u, 0xFFFFu);
    cfgelement_set_handlers(elm, (void *)&s_state.persist_range_from, (void *)&s_state.persist_range_from);
    elm = cfgmodule_register_new_element(cmod, (char *)"range_to", CFGENTYPE_UNSIGNED, 0xFFu, 0u, 0xFFFFu);
    cfgelement_set_handlers(elm, (void *)&s_state.persist_range_to, (void *)&s_state.persist_range_to);
    elm = cfgmodule_register_new_element(cmod, (char *)"use_symdb", CFGENTYPE_BOOL, 0);
    cfgelement_set_handlers(elm, (void *)&s_state.persist_use_symdb, (void *)&s_state.persist_use_symdb);
    elm = cfgmodule_register_new_element(cmod, (char *)"use_cdl", CFGENTYPE_BOOL, 0);
    cfgelement_set_handlers(elm, (void *)&s_state.persist_use_cdl, (void *)&s_state.persist_use_cdl);
    /* 0 = pasmo, 1 = sjasmplus (výchozí), 2 = sdcc-asz80 */
    elm = cfgmodule_register_new_element(cmod, (char *)"save_dialect", CFGENTYPE_UNSIGNED, (unsigned)DASM_DIALECT_SJASMPLUS, 0u, 2u);
    cfgelement_set_handlers(elm, (void *)&s_state.persist_dialect, (void *)&s_state.persist_dialect);
    elm = cfgmodule_register_new_element(cmod, (char *)"save_include_org", CFGENTYPE_BOOL, 1);
    cfgelement_set_handlers(elm, (void *)&s_state.persist_include_org, (void *)&s_state.persist_include_org);
    elm = cfgmodule_register_new_element(cmod, (char *)"save_include_bytes", CFGENTYPE_BOOL, 1);
    cfgelement_set_handlers(elm, (void *)&s_state.persist_include_bytes, (void *)&s_state.persist_include_bytes);
    elm = cfgmodule_register_new_element(cmod, (char *)"save_uppercase", CFGENTYPE_BOOL, 0);
    cfgelement_set_handlers(elm, (void *)&s_state.persist_uppercase, (void *)&s_state.persist_uppercase);
    /* save_path: TEXT, cfgelement_bind() dělá strdup a free přes ukazatel (nesmí být NULL pro knihovnu) */
    elm = cfgmodule_register_new_element(cmod, (char *)"save_path", CFGENTYPE_TEXT, (char *)"disasm.asm");
    cfgelement_bind(elm, (void *)&s_state.persist_save_path);
    /* před zápisem INI se stav okna zkopíruje do zrcadla */
    cfgmodule_set_save_cb(cmod, cfg_save_cb, NULL);
}


extern "C" void dasm_window_apply_persisted(void)
{
    apply_persisted();
}


/* =========================================================================
 *  Rozhraní pro testy
 * ========================================================================= */

extern "C" void dasm_window_test_set_reader(dasm_window_read_fn fn)
{
    s_test_reader = fn;
}

extern "C" void dasm_window_test_set_range(uint16_t from, uint16_t to)
{
    s_state.range_from = from;
    s_state.range_to = to;
}

extern "C" void dasm_window_test_set_sources(bool use_symdb, bool use_cdl)
{
    s_state.use_symdb = use_symdb;
    s_state.use_cdl = use_cdl;
}

extern "C" bool dasm_window_test_run(void)
{
    return dasm_window_run();
}

extern "C" void dasm_window_test_copy(void)
{
    dasm_window_copy_clipboard();
}

extern "C" void dasm_window_test_reset(void)
{
    s_state.listed = false;
    s_state.rows.clear();
    s_state.labels.clear();
    s_state.label_at_addr.clear();
    s_state.snap.clear();
    s_state.has_sel = false;
    s_state.ctx_request = false;
    s_state.status[0] = '\0';
    s_state.status_tone = UI_STATUS_IDLE;
    s_state.save_request_open = false;
    s_state.confirm_overwrite = false;
    s_state.save_error[0] = '\0';
    s_state.save_path_confirmed[0] = '\0';
    s_state.range_from = 0x0000;
    s_state.range_to = 0x00FF;
    s_state.use_symdb = false;
    s_state.use_cdl = false;
    s_test_notice = false;
    s_test_save_open = false;
}

extern "C" void dasm_window_test_set_save_path(const char *path)
{
    g_strlcpy(s_state.save_path, path ? path : "", sizeof(s_state.save_path));
}

extern "C" const char *dasm_window_test_save_path(void)
{
    return s_state.save_path;
}

extern "C" void dasm_window_test_set_dialect(int dialect)
{
    if (dialect >= (int)DASM_DIALECT_PASMO && dialect <= (int)DASM_DIALECT_SDCC_ASZ80) s_state.save_dialect = (dasm_dialect_t)dialect;
}

extern "C" bool dasm_window_test_notice_shown(void)
{
    return s_test_notice;
}

extern "C" bool dasm_window_test_save_open(void)
{
    return s_test_save_open;
}

extern "C" const char *dasm_window_test_status(int *tone)
{
    if (tone) *tone = (int)s_state.status_tone;
    return s_state.status;
}

extern "C" int dasm_window_test_rows(void)
{
    return s_state.listed ? (int)s_state.rows.size() : -1;
}


#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
