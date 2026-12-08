/**
 * @file   pcg_window.cpp
 * @brief  Lepidlo okna PCG Editor pro MZ-1500: snímek stavu stroje, registrace a volby v INI (viz pcg_window.h).
 *
 * Jednou za snímek UI naplní @ref st_PCG_SNAPSHOT:
 *  - roviny PCG ze tří regionů `REGION_KIND_PCG_1500` (sub_id 0 až 2, 2000h bajtů),
 *  - text a atributy buněk z regionů `REGION_KIND_VRAM_700_CHAR` a `REGION_KIND_VRAM_700_ATTR`
 *    (offset 0, 400h bajtů), kódy a povolení PCG z týchž regionů (offset 400h, 400h bajtů),
 *  - CG-ROM z regionu `REGION_KIND_CGROM` (sub_id 0, 1000h bajtů; region je ve výčtu MZ-1500
 *    vždy, čte se bez ohledu na mapování),
 *  - paletu 0F1h a DMD z kopie stavu GDG (gdg_mirror_snapshot()),
 *  - tabulku barev displeje podle zvoleného schématu (display_get_default_color_schema()).
 * ID regionů se hledají jen při změně generace rozložení (dbgapi_regions_layout_gen())
 * nebo po neúspěšném čtení; čtení samo nový výčet nedělá. Čtení za běhu emulace je bez
 * zámku a bez vedlejších účinků, ale není atomické (roviny mohou být z různých okamžiků
 * snímku emulace); v pauze je kopie přesná. Při zmrazení se snímek neobnovuje.
 *
 * Breakpointy z kontextových nabídek okna vytváří pcg_window_break_on_write() stávající
 * cestou debuggeru (fronta příkazů, dbg_ui_bp_create_with_init()); jádro se kvůli nim nemění.
 *
 * Zápis znaků z editoru jde příkazem fronty DBGAPI_CMD_REGIONS_WRITE_MULTI (tři roviny všech
 * změněných znaků v jednom bodě mezi instrukcemi, s vynuceným překreslením obrazu), paleta
 * osmi příkazy DBGAPI_CMD_IO_WRITE na port 0F1h (pcg_window_write_chars(),
 * pcg_window_write_palette()). Vlákno UI stav stroje samo nemění.
 *
 * Ovládání okna přes MCP (příkazy `pcg_window_get`, `pcg_window_set`, `pcg_window_action`):
 * imgui_pcg_window_cfg_init() zaregistruje v dispatch MCP háček pw_mcp_hook(), který dispatch
 * volá na vlákně UI mezi snímky ImGui. Háček zkontroluje okno emulátoru, naplní snímek jako
 * při kreslení a volání předá vrstvě těla pcg_view_mcp_run(). Zápisy do stroje a breakpointy
 * z volání MCP jdou s původem DBGAPI_CMD_ORIGIN_MCP (člen `origin`), z okna s původem
 * DBGAPI_CMD_ORIGIN_USER.
 * Převod popisu na parametry a hledání stejného breakpointu jsou čisté funkce
 * v pcg_bp_param.cpp (testovatelné bez emulátoru).
 *
 * Mimo MZ-1500 a v sestavě bez debuggeru jsou veřejné funkce prázdné (volají je
 * společné soubory UI).
 *
 * @par Vlákna
 * Jen UI vlákno.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#include "ui-imgui/debugger/pcg/pcg_window.h"
#include "mzarch/mzarch_config.h"

#if (MZARCH == 1500) && defined(MZ800EMU_CFG_DEBUGGER_ENABLED)

#include <string.h>

#include <glib.h>

#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/dbgapi_helpers.h"
#include "ui-imgui/debugger/pcg/pcg_bp_param.h"
#include "ui-imgui/debugger/pcg/pcg_view_mcp.h"
#include "ui-imgui/debugger/pcg/pcg_view_ui.h"
#ifdef MZ800EMU_CFG_MCP_SERVER_ENABLED
#include "emulator/mcp/dispatch.h"
#endif
#include "emulator/cfgmain.h"
#include "libs/cfgfile/cfgroot.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgelement.h"

extern "C" {
#include "emulator/debugger/breakpoints.h"
#include "emulator/debugger/dbgapi_regions.h"
#include "emulator/display.h"
#include "emulator/mzarch/mz1500/gdg/mz1500_gdg_mirror.h"
}
/* dbgapi_ui.h má vlastní extern "C" a tahá glib.h (C++ šablony), proto mimo blok extern "C". */
#include "emulator/debugger/dbgapi_ui.h"

/** @brief Délka čtené části VRAM (text, atributy, kódy PCG, bajty PCGHI). */
#define PW_VRAM_PART_LEN 0x400u
/** @brief Offset části PCG v regionech VRAM 700 char a attr (0D400h a 0DC00h); text a atributy jsou na offsetu 0. */
#define PW_VRAM_PART_OFFSET 0x400u

/**
 * @brief Stav lepidla.
 *
 * Invarianty: `ids_valid == true` znamená, že `id_plane`, `id_vchar`, `id_vattr` a `id_cgrom`
 * jsou ID regionů z výčtu s generací `gen`; `looked_up == false` znamená, že výčet ještě neproběhl.
 * Nový výčet (dbgapi_regions_refresh()) proběhne nejvýš jednou za změnu generace a nejvýš
 * jednou navíc po neúspěšném čtení (`retried`), ne každý snímek.
 * `origin` je DBGAPI_CMD_ORIGIN_MCP jen po dobu volání háčku MCP (pw_mcp_hook()), jinak
 * DBGAPI_CMD_ORIGIN_USER.
 */
typedef struct st_PCG_WINDOW {
    st_PCG_SNAPSHOT snap;        /**< snímek předávaný tělu */
    uint32_t gen;                /**< generace rozložení, pro kterou platí ID */
    bool looked_up;              /**< výčet regionů už proběhl */
    bool retried;                /**< pro generaci `gen` už proběhl opakovaný výčet po neúspěšném čtení */
    bool ids_valid;              /**< ID regionů jsou nalezená */
    int id_plane[3];             /**< ID regionů rovin PCG 1 až 3 */
    int id_vchar;                /**< ID regionu VRAM 700 char */
    int id_vattr;                /**< ID regionu VRAM 700 attr */
    int id_cgrom;                /**< ID regionu CG-ROM */
    en_DBGAPI_CMD_ORIGIN origin; /**< původ zápisů do stroje a breakpointů (USER z okna, MCP z háčku MCP) */
} st_PCG_WINDOW;

/** @brief Stav lepidla (nulová inicializace = původ DBGAPI_CMD_ORIGIN_USER). */
static st_PCG_WINDOW s_pw;

static_assert(DBGAPI_CMD_ORIGIN_USER == 0, "zero-initialised origin must be USER");

/**
 * @brief Najde ID regionů rovin, VRAM a CG-ROM v novém výčtu.
 * @post `ids_valid` říká, zda se našly všechny; `gen` je generace výčtu.
 */
static void pw_lookup_ids(void)
{
    dbgapi_regions_refresh();
    st_REGION_DESC d;
    bool ok = true;
    for (int i = 0; i < 3; i++) {
        if (dbgapi_regions_find_kind(REGION_KIND_PCG_1500, i, &d)) {
            s_pw.id_plane[i] = d.id;
        } else {
            ok = false;
        }
    }
    if (dbgapi_regions_find_kind(REGION_KIND_VRAM_700_CHAR, 0, &d)) s_pw.id_vchar = d.id;
    else ok = false;
    if (dbgapi_regions_find_kind(REGION_KIND_VRAM_700_ATTR, 0, &d)) s_pw.id_vattr = d.id;
    else ok = false;
    if (dbgapi_regions_find_kind(REGION_KIND_CGROM, 0, &d)) s_pw.id_cgrom = d.id;
    else ok = false;
    s_pw.ids_valid = ok;
    s_pw.looked_up = true;
    s_pw.gen = dbgapi_regions_layout_gen();
}

/**
 * @brief Přečte roviny, čtyři části VRAM a CG-ROM z regionů.
 * @return true = všechna čtení vrátila celou délku.
 */
static bool pw_read_regions(void)
{
    for (int i = 0; i < 3; i++) {
        if (dbgapi_regions_read(s_pw.id_plane[i], 0, s_pw.snap.plane[i], MZ1500_PCG_PLANE_SIZE) != (int)MZ1500_PCG_PLANE_SIZE) return false;
    }
    if (dbgapi_regions_read(s_pw.id_vchar, 0, s_pw.snap.vram_text, PW_VRAM_PART_LEN) != (int)PW_VRAM_PART_LEN) return false;
    if (dbgapi_regions_read(s_pw.id_vattr, 0, s_pw.snap.vram_attr, PW_VRAM_PART_LEN) != (int)PW_VRAM_PART_LEN) return false;
    if (dbgapi_regions_read(s_pw.id_vchar, PW_VRAM_PART_OFFSET, s_pw.snap.vram_code, PW_VRAM_PART_LEN) != (int)PW_VRAM_PART_LEN) return false;
    if (dbgapi_regions_read(s_pw.id_vattr, PW_VRAM_PART_OFFSET, s_pw.snap.vram_hi, PW_VRAM_PART_LEN) != (int)PW_VRAM_PART_LEN) return false;
    if (dbgapi_regions_read(s_pw.id_cgrom, 0, s_pw.snap.cgrom, MZ1500_CGROM_SIZE) != (int)MZ1500_CGROM_SIZE) return false;
    return true;
}

/**
 * @brief Naplní snímek stavu stroje; při zmrazení nic nedělá.
 * @post `snap.valid` říká, zda se čtení podařilo.
 */
static void pw_fill_snapshot(void)
{
    if (pcg_view_ui_frozen()) return;

    /* výčet jen poprvé a při změně generace (chybějící regiony nevedou k výčtu každý snímek) */
    if (!s_pw.looked_up || dbgapi_regions_layout_gen() != s_pw.gen) {
        pw_lookup_ids();
        s_pw.retried = false;
    }
    bool ok = s_pw.ids_valid && pw_read_regions();
    if (!ok && s_pw.ids_valid && !s_pw.retried) {
        /* čtení selhalo s nalezenými ID: sestava se mohla změnit, aniž by výčet udělal někdo
         * jiný; jeden nový výčet a pokus, pro tuto generaci už jen jednou */
        s_pw.retried = true;
        const uint32_t gen_before = s_pw.gen;
        pw_lookup_ids();
        if (s_pw.gen != gen_before) s_pw.retried = false;
        ok = s_pw.ids_valid && pw_read_regions();
    }

    st_GDG_MIRROR_MZ1500 m;
    gdg_mirror_snapshot(&m);
    for (int i = 0; i < 8; i++) s_pw.snap.palette[i] = (uint8_t)(m.mode1500_color[i] & 0x07);
    s_pw.snap.dmd = m.regDMD;

    const uint32_t *table = display_get_default_color_schema();
    if (table) {
        memcpy(s_pw.snap.color_rgb, table, sizeof(s_pw.snap.color_rgb));
    } else {
        ok = false;
    }
    s_pw.snap.valid = ok;
}

extern "C" void pcg_window_render(bool *p_open)
{
    pw_fill_snapshot();
    pcg_view_ui_render(&s_pw.snap, p_open);
    if (!*p_open) pcg_view_ui_release();
}

extern "C" void pcg_window_focus_char(unsigned code)
{
    pcg_view_ui_focus_char(code);
    if (g_gui) g_gui->showPcgEditorWindow = true;
}

extern "C" en_PCG_BP_RESULT pcg_window_break_on_write(const st_PCG_BP_SPEC *spec, int *out_id)
{
    /* stejný breakpoint už je: nový nevytvářet (opakovaný klik v nabídce) */
    const GArray *bpts = g_breakpoints.breakpoints;
    const int same = bpts ? pcg_bp_param_find_same((const st_BPT *)bpts->data, bpts->len, spec) : -1;
    if (same >= 0) {
        if (out_id) *out_id = same;
        return PCG_BP_RESULT_EXISTS;
    }
    st_DBGAPI_BP_UPDATE_PARAM p;
    pcg_bp_param_from_spec(spec, &p);
    int id = -1;
    bool ok;
    if (s_pw.origin == DBGAPI_CMD_ORIGIN_MCP) {
        /* volání MCP: stejný příkaz jako dbg_ui_bp_create_with_init(), ale s původem MCP
         * (revize stavu se zdrojem MCP, poslední akce uživatele beze změny) */
        p.id = -1; /* invariant vytvoření, jako dbg_ui_bp_create_with_init() */
        ok = dbgapi_ui_submit_cmd_sync_ex(&g_dbgapi_cmdrq_queue, DBGAPI_CMD_BP_CREATE_WITH_INIT, DBGAPI_CMD_ORIGIN_MCP, &p, NULL,
                                          DBG_UI_DEFAULT_TIMEOUT_MS) == DBGAPI_SUBMIT_OK;
        if (ok) id = p.id;
    } else {
        ok = dbg_ui_bp_create_with_init(&p, &id);
    }
    if (out_id) *out_id = ok ? id : -1;
    return ok ? PCG_BP_RESULT_CREATED : PCG_BP_RESULT_FAILED;
}

extern "C" bool pcg_window_write_chars(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const st_PCG_EDIT_SET *chars)
{
    static st_PCG_EDIT_RUN runs[PCG_EDIT_RUNS_MAX];
    /* tři položky na úsek; 512 úseků * 3 = 1536 položek a nejvýš 3 * 2000h bajtů jsou v mezích příkazu */
    static st_DBGAPI_REGIONS_WRITE_ITEM items[3 * PCG_EDIT_RUNS_MAX];
    const unsigned n = mz1500_pcg_edit_set_runs(chars, runs);
    if (n == 0) return true;
    if (!s_pw.looked_up || dbgapi_regions_layout_gen() != s_pw.gen) pw_lookup_ids();

    for (int attempt = 0; attempt < 2; attempt++) {
        if (!s_pw.ids_valid) return false;
        uint32_t total = 0;
        for (unsigned i = 0; i < n; i++) {
            const uint32_t off = (uint32_t)runs[i].first * 8u;
            const uint32_t len = (uint32_t)runs[i].count * 8u;
            for (unsigned p = 0; p < 3; p++) {
                st_DBGAPI_REGIONS_WRITE_ITEM *it = &items[i * 3u + p];
                it->region_id = s_pw.id_plane[p];
                it->offset = off;
                it->data = &plane[p][off];
                it->len = len;
                total += len;
            }
        }
        st_DBGAPI_REGIONS_WRITE_MULTI_PARAM prm;
        memset(&prm, 0, sizeof(prm));
        prm.items = items;
        prm.count = n * 3u;
        prm.layout_gen = s_pw.gen;
        prm.refresh_screen = 1;
        prm.out_count = -1;
        prm.out_failed_item = -1;
        const en_DBGAPI_SUBMIT_STATUS st = dbgapi_ui_submit_cmd_sync_ex(&g_dbgapi_cmdrq_queue, DBGAPI_CMD_REGIONS_WRITE_MULTI,
                                                                        s_pw.origin, &prm, NULL, PCG_WINDOW_WRITE_TIMEOUT_MS);
        if (st == DBGAPI_SUBMIT_OK && prm.out_count == (int)total) return true;
        if (prm.out_count != DBGAPI_REGIONS_ERR_STALE) return false;
        /* sestava regionů se mezitím změnila: jeden nový výčet a opakování */
        pw_lookup_ids();
    }
    return false;
}

extern "C" bool pcg_window_write_palette(const uint8_t palette[8])
{
    for (unsigned i = 0; i < 8; i++) {
        st_DBGAPI_IO_PARAM p;
        memset(&p, 0, sizeof(p));
        p.port = 0xF1;
        p.value = (uint8_t)((i << 4) | (palette[i] & 0x07u)); /* bity 6-4 položka, bity 2-0 barva */
        const en_DBGAPI_SUBMIT_STATUS st = dbgapi_ui_submit_cmd_sync_ex(&g_dbgapi_cmdrq_queue, DBGAPI_CMD_IO_WRITE, s_pw.origin, &p,
                                                                        NULL, PCG_WINDOW_WRITE_TIMEOUT_MS);
        if (st != DBGAPI_SUBMIT_OK) return false;
    }
    return true;
}

#ifdef MZ800EMU_CFG_MCP_SERVER_ENABLED
/**
 * @brief Testovací výjimka: tělo okna obslouží volání MCP i bez okna emulátoru.
 *
 * Slouží jen testům v MCP pipe (`--headless`), kde okno emulátoru není: proměnná prostředí
 * `MZ800EMU_TEST_PCG_WINDOW_NO_GUI` = `1` dovolí háčku vykonat volání nad stavem těla okna.
 * Okno se bez okna emulátoru nekreslí; otevření a zavření mění jen příznak
 * `g_gui->showPcgEditorWindow` (nulový zástupce MyImGui v bezhlavém režimu). Proměnná se čte
 * jednou, při prvním volání (g_once_init_enter()). Jen s volbou MZ_TEST_HOOKS (define
 * MZ800EMU_TEST_HOOKS); bez ní (distribuce) je výjimka vždy vypnutá.
 *
 * @return true = výjimka je zapnutá.
 * @pre Vlákno UI.
 */
static bool pw_mcp_no_gui_allowed(void)
{
#ifdef MZ800EMU_TEST_HOOKS
    static gsize s_init = 0;
    static bool s_allowed = false;
    if (g_once_init_enter(&s_init)) {
        const char *v = g_getenv("MZ800EMU_TEST_PCG_WINDOW_NO_GUI");
        s_allowed = (v != NULL && strcmp(v, "1") == 0);
        g_once_init_leave(&s_init, 1);
    }
    return s_allowed;
#else
    return false;
#endif
}

/**
 * @brief Háček dispatch MCP: vykoná volání `pcg_window_get`, `pcg_window_set` nebo `pcg_window_action`.
 *
 * Postup: bez okna emulátoru (`g_gui == NULL` nebo `g_gui->win == NULL`, tedy `--headless`,
 * `--mcp-pipe` nebo zavřené hlavní okno) vrátí MCP_PCG_WIN_NO_GUI a nic nezmění, pokud není
 * zapnutá testovací výjimka (pw_mcp_no_gui_allowed()). Jinak naplní snímek stavu stroje jako
 * při kreslení okna (při Freeze beze změny), po dobu volání přepne původ zápisů do stroje
 * a breakpointů na DBGAPI_CMD_ORIGIN_MCP a volání předá vrstvě těla pcg_view_mcp_run(). Požadavek
 * vrstvy na otevření nebo zavření okna nastaví `g_gui->showPcgEditorWindow` (okno se ukáže
 * nebo skryje při příštím snímku).
 *
 * @param call Volání; vlastní ho dispatch, platí do návratu. Háček vyplní výstupní pole.
 * @pre Vlákno UI, mimo snímek ImGui (úloha cfgmain_ui_call()). Funkce nevolá ImGui.
 * @post `s_pw.origin == DBGAPI_CMD_ORIGIN_USER`. Zápisy do stroje a breakpointy z volání skončily.
 */
static void pw_mcp_hook(st_MCP_PCG_WIN_CALL *call)
{
    if (!g_gui || (!g_gui->win && !pw_mcp_no_gui_allowed())) {
        call->result = MCP_PCG_WIN_NO_GUI;
        call->state_valid = false;
        return;
    }
    pw_fill_snapshot();
    int req = -1;
    s_pw.origin = DBGAPI_CMD_ORIGIN_MCP;
    pcg_view_mcp_run(call, &s_pw.snap, g_gui->showPcgEditorWindow, &req);
    s_pw.origin = DBGAPI_CMD_ORIGIN_USER;
    if (req == 1) g_gui->showPcgEditorWindow = true;
    else if (req == 0) g_gui->showPcgEditorWindow = false;
}
#endif /* MZ800EMU_CFG_MCP_SERVER_ENABLED */

/**
 * @brief Háček načtení prvku `layout_sections`: text úseků -> rozvržení okna.
 *
 * Text drží prvek (vlastník je knihovna cfg, cfgelement_get_text_value()); tělo si ho jen
 * přečte a rozvržení určí hned. Chybný, neplatný nebo prázdný text (prvek v INI chybí,
 * výchozí hodnota "") dá jeden úsek z `layout_group` (INI ze starší verze okna). Prvky `layout_width`
 * a `layout_group` jsou registrované dřív, takže jsou v tu chvíli už načtené.
 *
 * @param e    st_CFGELEMENT* prvku `layout_sections`.
 * @param data Nepoužito.
 * @pre Vlákno UI (modul má vlastníka CFGOWNER_UI).
 */
static void pw_cfg_propagate_sections(void *e, void *data)
{
    (void)data;
    (void)pcg_view_ui_layout_load_text(cfgelement_get_text_value((CFGELM *)e));
}

/**
 * @brief Háček uložení prvku `layout_sections`: rozvržení okna -> text úseků.
 *
 * cfgelement_set_text_value() text zkopíruje do paměti prvku (cfgcommon_set_text()), buffer
 * na zásobníku tedy stačí.
 *
 * @param e    st_CFGELEMENT* prvku `layout_sections`.
 * @param data Nepoužito.
 * @pre Vlákno UI.
 * @post Textová hodnota prvku odpovídá úsekům, které arch ukazuje.
 */
static void pw_cfg_save_sections(void *e, void *data)
{
    (void)data;
    char buf[PCG_VIEW_LAYOUT_TEXT_MAX];
    pcg_view_ui_layout_save_text(buf, sizeof(buf));
    cfgelement_set_text_value((CFGELM *)e, buf);
}

/**
 * @brief Háček uložení prvku `layout_width`: šířka rozvržení k uložení (pcg_view_ui_layout_for_save()).
 *
 * Šířka se ukládá z téhož rozvržení jako úseky: při neplatné kombinaci na liště (blok širší
 * než arch) se uloží šířka posledního platného rozvržení, ne šířka z lišty.
 *
 * @param e    st_CFGELEMENT* prvku `layout_width`.
 * @param data Nepoužito.
 * @pre Vlákno UI.
 */
static void pw_cfg_save_width(void *e, void *data)
{
    (void)data;
    st_PCG_VIEW_LAYOUT l;
    pcg_view_ui_layout_for_save(&l);
    cfgelement_set_unsigned_value((CFGELM *)e, l.width);
}

/**
 * @brief Háček uložení prvku `layout_group`: předvolba prvního úseku rozvržení k uložení (u vlastního pravidla 0).
 * @param e    st_CFGELEMENT* prvku `layout_group`.
 * @param data Nepoužito.
 * @pre Vlákno UI.
 */
static void pw_cfg_save_group(void *e, void *data)
{
    (void)data;
    st_PCG_VIEW_LAYOUT l;
    pcg_view_ui_layout_for_save(&l);
    const en_PCG_VIEW_GROUP g = l.sec[0].group;
    cfgelement_set_unsigned_value((CFGELM *)e,
                                  (g == PCG_VIEW_GROUP_2X2_ROWS || g == PCG_VIEW_GROUP_2X2_COLS) ? (unsigned)g : (unsigned)PCG_VIEW_GROUP_NONE);
}

/**
 * @brief Zaregistruje prvky voleb okna do modulu [PCG_EDITOR_UI].
 *
 * Prvky ukazují přímo do struktury voleb těla (pcg_view_ui_opts()); hodnoty mimo rozsah
 * tělo při kreslení opraví. Typ BOOL pracuje s `int`; typ UNSIGNED zapisuje `unsigned`
 * do pole typu `int` (stejná velikost, hodnoty jsou nezáporné).
 *
 * Úseky rozvržení jsou v prvku `layout_sections` (typ TEXT, háčky
 * pw_cfg_propagate_sections() a pw_cfg_save_sections()), např. `000:1x1;100:2x2c;200:c2,2,16,1`.
 * Prvek `layout_group` zůstává kvůli INI ze starší verze okna bez úseků: ukládá se předvolba prvního úseku
 * (u vlastního pravidla 0) a použije se, jen když `layout_sections` chybí nebo je neplatný.
 * `layout_width`, `layout_group` a `layout_sections` se ukládají háčky ze stejného rozvržení
 * (pcg_view_ui_layout_for_save()), aby šířka a úseky v INI vždy patřily k sobě.
 *
 * @param cmod Modul konfigurace s vlastníkem CFGOWNER_UI.
 */
static void pw_register_persistence(CFGMOD *cmod)
{
    st_PCG_VIEW_OPTS *o = pcg_view_ui_opts();
    CFGELM *elm = cfgmodule_register_new_element(cmod, (char *)"layout_width", CFGENTYPE_UNSIGNED, PCG_VIEW_DEFAULT_WIDTH, PCG_VIEW_WIDTH_MIN,
                                                 PCG_VIEW_WIDTH_MAX);
    /* šířka, předvolba a úseky se načítají do voleb těla, ukládají se z jednoho rozvržení (háčky uložení) */
    cfgelement_set_handlers(elm, (void *)&o->layout_width, NULL);
    cfgelement_set_save_cb(elm, pw_cfg_save_width, NULL);
    elm = cfgmodule_register_new_element(cmod, (char *)"layout_group", CFGENTYPE_UNSIGNED, (int)PCG_VIEW_GROUP_NONE, (int)PCG_VIEW_GROUP_NONE,
                                         (int)PCG_VIEW_GROUP_2X2_COLS);
    cfgelement_set_handlers(elm, (void *)&o->layout_group, NULL);
    cfgelement_set_save_cb(elm, pw_cfg_save_group, NULL);
    elm = cfgmodule_register_new_element(cmod, (char *)"layout_sections", CFGENTYPE_TEXT, (char *)"");
    cfgelement_set_propagate_cb(elm, pw_cfg_propagate_sections, NULL);
    cfgelement_set_save_cb(elm, pw_cfg_save_sections, NULL);
    /* zoom: 0 Fit, 1 až 8 pevné zvětšení, 9 Fit width (výchozí pro nové INI); dosavadní hodnoty zachovávají význam */
    elm = cfgmodule_register_new_element(cmod, (char *)"zoom", CFGENTYPE_UNSIGNED, PCG_VIEW_ZOOM_FIT_WIDTH, PCG_VIEW_ZOOM_FIT,
                                         PCG_VIEW_ZOOM_FIT_WIDTH);
    cfgelement_set_handlers(elm, (void *)&o->zoom, (void *)&o->zoom);
    elm = cfgmodule_register_new_element(cmod, (char *)"view", CFGENTYPE_UNSIGNED, (int)PCG_VIEW_COLOR, (int)PCG_VIEW_COLOR, (int)PCG_VIEW_GREEN);
    cfgelement_set_handlers(elm, (void *)&o->view, (void *)&o->view);
    elm = cfgmodule_register_new_element(cmod, (char *)"palette_mode", CFGENTYPE_UNSIGNED, (int)PCG_VIEW_PAL_MACHINE, (int)PCG_VIEW_PAL_MACHINE,
                                         (int)PCG_VIEW_PAL_IDENTITY);
    cfgelement_set_handlers(elm, (void *)&o->palette_mode, (void *)&o->palette_mode);
    elm = cfgmodule_register_new_element(cmod, (char *)"hl_used", CFGENTYPE_BOOL, 0);
    cfgelement_set_handlers(elm, (void *)&o->hl_used, (void *)&o->hl_used);
    elm = cfgmodule_register_new_element(cmod, (char *)"hl_changed", CFGENTYPE_BOOL, 1);
    cfgelement_set_handlers(elm, (void *)&o->hl_changed, (void *)&o->hl_changed);
    /* aktivní záložka: 0 Characters, 1 Screen, 2 Sprites */
    elm = cfgmodule_register_new_element(cmod, (char *)"tab", CFGENTYPE_UNSIGNED, PCG_VIEW_TAB_CHARACTERS, PCG_VIEW_TAB_CHARACTERS,
                                         PCG_VIEW_TAB_SPRITES);
    cfgelement_set_handlers(elm, (void *)&o->tab, (void *)&o->tab);
    /* záložka Screen: zvětšení mapy (hodnoty jako zoom, výchozí Fit), vrstvy, mřížka, tlumení buněk bez PCG */
    elm = cfgmodule_register_new_element(cmod, (char *)"scr_zoom", CFGENTYPE_UNSIGNED, PCG_VIEW_ZOOM_FIT, PCG_VIEW_ZOOM_FIT,
                                         PCG_VIEW_ZOOM_FIT_WIDTH);
    cfgelement_set_handlers(elm, (void *)&o->scr_zoom, (void *)&o->scr_zoom);
    elm = cfgmodule_register_new_element(cmod, (char *)"scr_layers", CFGENTYPE_UNSIGNED, (int)PCG_SCREEN_LAYERS_ALL, (int)PCG_SCREEN_LAYERS_ALL,
                                         (int)PCG_SCREEN_LAYERS_TEXT);
    cfgelement_set_handlers(elm, (void *)&o->scr_layers, (void *)&o->scr_layers);
    elm = cfgmodule_register_new_element(cmod, (char *)"scr_grid", CFGENTYPE_BOOL, 1);
    cfgelement_set_handlers(elm, (void *)&o->scr_grid, (void *)&o->scr_grid);
    elm = cfgmodule_register_new_element(cmod, (char *)"scr_hl_pcg", CFGENTYPE_BOOL, 0);
    cfgelement_set_handlers(elm, (void *)&o->scr_hl_pcg, (void *)&o->scr_hl_pcg);
    /* záložka Sprites: zvětšení náhledu spritu (hodnoty jako zoom, výchozí Fit); sprity samy se do INI neukládají */
    elm = cfgmodule_register_new_element(cmod, (char *)"spr_zoom", CFGENTYPE_UNSIGNED, PCG_VIEW_ZOOM_FIT, PCG_VIEW_ZOOM_FIT,
                                         PCG_VIEW_ZOOM_FIT_WIDTH);
    cfgelement_set_handlers(elm, (void *)&o->spr_zoom, (void *)&o->spr_zoom);
    /* záložka Characters: pohled 0 Sheet, 1 Canvas; plátno: zvětšení (0 Fit, 1 až 7 = 4 až 48 px na bod),
     * mřížka bodů, nástroj, barvy A a B; inverze: maska rovin (bit 0 modrá, 1 červená, 2 zelená) */
    elm = cfgmodule_register_new_element(cmod, (char *)"chars_view", CFGENTYPE_UNSIGNED, PCG_VIEW_CHARS_SHEET, PCG_VIEW_CHARS_SHEET,
                                         PCG_VIEW_CHARS_CANVAS);
    cfgelement_set_handlers(elm, (void *)&o->chars_view, (void *)&o->chars_view);
    elm = cfgmodule_register_new_element(cmod, (char *)"cnv_zoom", CFGENTYPE_UNSIGNED, 0, 0, PCG_CNV_ZOOM_MAX);
    cfgelement_set_handlers(elm, (void *)&o->cnv_zoom, (void *)&o->cnv_zoom);
    elm = cfgmodule_register_new_element(cmod, (char *)"cnv_grid", CFGENTYPE_BOOL, 1);
    cfgelement_set_handlers(elm, (void *)&o->cnv_grid, (void *)&o->cnv_grid);
    elm = cfgmodule_register_new_element(cmod, (char *)"cnv_tool", CFGENTYPE_UNSIGNED, (int)PCG_CNV_TOOL_PENCIL, (int)PCG_CNV_TOOL_PENCIL,
                                         (int)PCG_CNV_TOOL_PICK);
    cfgelement_set_handlers(elm, (void *)&o->cnv_tool, (void *)&o->cnv_tool);
    elm = cfgmodule_register_new_element(cmod, (char *)"cnv_color_a", CFGENTYPE_UNSIGNED, 7, 0, 7);
    cfgelement_set_handlers(elm, (void *)&o->cnv_color_a, (void *)&o->cnv_color_a);
    elm = cfgmodule_register_new_element(cmod, (char *)"cnv_color_b", CFGENTYPE_UNSIGNED, 0, 0, 7);
    cfgelement_set_handlers(elm, (void *)&o->cnv_color_b, (void *)&o->cnv_color_b);
    elm = cfgmodule_register_new_element(cmod, (char *)"inv_mask", CFGENTYPE_UNSIGNED, 7, 1, 7);
    cfgelement_set_handlers(elm, (void *)&o->inv_mask, (void *)&o->inv_mask);
}

extern "C" void imgui_pcg_window_cfg_init(void)
{
    static bool registered = false;
    if (registered) return;
    registered = true;
#ifdef MZ800EMU_CFG_MCP_SERVER_ENABLED
    /* háček MCP v GUI i bez okna (okno emulátoru háček zjistí sám); odregistrace se nedělá:
     * cfgmain_exit_finish() po zastavení MCP zastaví požadavky na vlákno UI dřív, než se ruší UI */
    mcp_dispatch_set_pcg_window_hook(pw_mcp_hook);
#endif
    CFGMOD *cmod = cfgroot_register_new_module(g_cfgmain, (char *)"PCG_EDITOR_UI");
    if (!cmod) return; /* duplicitní modul: okno pojede bez persistence */
    cfgmodule_set_registration_owner(cmod, CFGOWNER_UI); /* sekce UI: háčky volá jen vlákno UI */
    pw_register_persistence(cmod);
    cfgmodule_parse(cmod);
    cfgmodule_propagate(cmod);
}

#else /* mimo MZ-1500 nebo bez debuggeru: prázdná těla */

extern "C" void pcg_window_render(bool *p_open)
{
    (void)p_open;
}

extern "C" void pcg_window_focus_char(unsigned code)
{
    (void)code;
}

extern "C" void imgui_pcg_window_cfg_init(void)
{
}

extern "C" en_PCG_BP_RESULT pcg_window_break_on_write(const st_PCG_BP_SPEC *spec, int *out_id)
{
    (void)spec;
    if (out_id) *out_id = -1;
    return PCG_BP_RESULT_FAILED;
}

extern "C" bool pcg_window_write_chars(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const st_PCG_EDIT_SET *chars)
{
    (void)plane;
    (void)chars;
    return false;
}

extern "C" bool pcg_window_write_palette(const uint8_t palette[8])
{
    (void)palette;
    return false;
}

#endif
