/**
 * @file   test_d10a_windows.cpp
 * @brief  Testy oken Callstack (experimental) a Disassembler (src/ui-imgui) bez okna systému.
 *
 * Bez okna SDL a bez rendereru: kontext ImGui jen počítá rozvržení. Myš
 * a klávesy se vkládají do fronty událostí ImGui; polohy prvků se berou ze
 * značek ui_test_mark(), které okna kladou za své prvky. Pomocné funkce
 * fronty dbgapi (dbg_ui_callstack_set_active(), dbg_ui_callstack_reset(), ...)
 * a skoky do jiných oken nahrazují stuby tohoto souboru. Zásobník volání
 * dostává panel přes dbg_callstack_test_inject() (obnova z jádra je pak
 * vypnutá), paměť čte Disassembler přes čtecí funkci testu.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#include <stdio.h>
#include <string.h>

#include <glib.h>
#include <glib/gstdio.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "libs/igfd/ImGuiFileDialog.h"

extern "C" {
#include "mztest.h"
#include "unity.h"
}

#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/callstack_window/callstack_window.h"
#include "ui-imgui/debugger/dasm_window/dasm_window.h"
#include "ui-imgui/debugger/dasm_window/dasm_window_logic.h"
#include "ui-imgui/debugger/dbgapi_helpers.h"
#include "ui-imgui/debugger/debugger_state.h"
#include "ui-imgui/debugger/sections/dbg_callstack.h"
#include "ui-imgui/debugger/sections/dbg_disassembled.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_widgets.h"

/** @brief UI globál, který jinak vytváří sdlapp_imgui_video.cpp. */
static MyImGui s_gui;
MyImGui *g_gui = &s_gui;
/** @brief Stav UI debuggeru, který jinak definuje debugger_state.cpp (takt obnovy zůstává vypnutý). */
DebuggerUIState g_dbg_ui;

/* ================================================================
 * Stuby
 * ================================================================ */

/** @brief Počet volání stubu dbg_ui_callstack_reset(). */
static int s_cs_reset_calls = 0;
/** @brief Počet volání stubu dbg_ui_callstack_set_active() a poslední požadovaný stav. */
static int s_cs_active_calls = 0;
static bool s_cs_active_last = false;
/** @brief Počet volání stubu skoku do disassembleru, poslední slot a adresa. */
static int s_disasm_calls = 0;
static int s_disasm_slot = -1;
static unsigned s_disasm_addr = 0;
/** @brief Počet volání stubu dbg_ui_bp_add() a poslední adresa. */
static int s_bp_calls = 0;
static unsigned s_bp_addr = 0;

/** @brief Stub přípravy souborového dialogu (skutečná je v ui-imgui/filechooser). */
void imgui_filechooser_prepare_config(baseui_fchooser_category_t cat, IGFD::FileDialogConfig &config)
{
    (void)cat;
    (void)config;
}

/** @brief Stub taktu obnovy debuggeru (v testu žádná obnova). */
void dbg_disassembled_frame_init(void) {}

void dbg_disasm_show_in_slot(int slot_idx, uint16_t addr)
{
    s_disasm_calls++;
    s_disasm_slot = slot_idx;
    s_disasm_addr = addr;
}

extern "C" bool dbg_ui_callstack_set_active(bool active, bool *out_active)
{
    s_cs_active_calls++;
    s_cs_active_last = active;
    if (out_active) *out_active = active;
    return true;
}

extern "C" bool dbg_ui_callstack_reset(void)
{
    s_cs_reset_calls++;
    return true;
}

extern "C" bool dbg_ui_bp_add(uint16_t addr, int *out_id)
{
    s_bp_calls++;
    s_bp_addr = addr;
    if (out_id) *out_id = 1;
    return true;
}

extern "C" bool dbg_ui_set_reg(uint8_t reg_id, uint16_t value)
{
    (void)reg_id;
    (void)value;
    return true;
}

/* ================================================================
 * Paměť a schránka
 * ================================================================ */

/** @brief Paměť, kterou čte Disassembler v testu (samé NOP, není-li řečeno jinak). */
static uint8_t s_mem[0x10000];

/**
 * @brief Čtecí funkce paměti pro Disassembler.
 * @param addr Adresa.
 * @param user Nepoužito.
 * @return Bajt z s_mem.
 */
static uint8_t dw_read(uint16_t addr, void *user)
{
    (void)user;
    return s_mem[addr];
}

/** @brief Poslední text, který okno vložilo do schránky. */
static char *s_clipboard = NULL;

/**
 * @brief Náhrada schránky platformy: text si zapamatuje.
 * @param ctx  Kontext (nepoužito).
 * @param text Text.
 */
static void dw_set_clipboard(ImGuiContext *ctx, const char *text)
{
    (void)ctx;
    g_free(s_clipboard);
    s_clipboard = g_strdup(text ? text : "");
}

/**
 * @brief Počet výskytů podřetězce.
 * @param hay    Prohledávaný text; NULL = 0.
 * @param needle Hledaný text.
 * @return Počet výskytů.
 */
static int dw_count(const char *hay, const char *needle)
{
    int n = 0;
    if (!hay) return 0;
    const size_t len = strlen(needle);
    for (const char *p = strstr(hay, needle); p; p = strstr(p + len, needle)) n++;
    return n;
}

/* ================================================================
 * Kontext ImGui a vstup
 * ================================================================ */

/**
 * @brief Vytvoří kontext ImGui bez okna a bez rendereru s písmy aplikace a s náhradou schránky.
 * @return Vytvořený kontext (je aktuální); ruší ho dw_context_destroy().
 */
static ImGuiContext *dw_context_create(void)
{
    ImGuiContext *ctx = ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = NULL;
    io.DisplaySize = ImVec2(2400.0f, 1600.0f);
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    ImGui::GetPlatformIO().Platform_SetClipboardTextFn = dw_set_clipboard;
    ui_fonts_load(io.Fonts, MZTEST_UI_RES_DIR);
    ui_scale_apply_to_imgui();
    return ctx;
}

/**
 * @brief Zruší kontext z dw_context_create().
 * @param ctx Kontext.
 */
static void dw_context_destroy(ImGuiContext *ctx)
{
    for (ImTextureData *tex : ImGui::GetPlatformIO().Textures) {
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
    ui_fonts_load(NULL, NULL);
    ImGui::DestroyContext(ctx);
}

/** @brief Funkce, která v jednom snímku vykreslí zkoušené okno. */
typedef void (*dw_draw_fn)(void);

/** @brief Okno kreslené funkcí dw_frame(). */
static dw_draw_fn s_draw = NULL;

/** @brief Jeden snímek se zkoušeným oknem. */
static void dw_frame(void)
{
    ImGui::NewFrame();
    if (s_draw) s_draw();
    ImGui::EndFrame();
}

/**
 * @brief Několik snímků po sobě.
 * @param n Počet snímků.
 */
static void dw_frames(int n)
{
    for (int i = 0; i < n; i++) dw_frame();
}

/**
 * @brief Klikne levým tlačítkem do středu obdélníku značky ui_test_mark() (čtyři snímky).
 * @param mark Jméno značky.
 */
static void dw_click_mark(const char *mark)
{
    const ImVec4 r = ui_test_rect(mark);
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, mark);
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
    dw_frame();
    io.AddMouseButtonEvent(0, true);
    dw_frame();
    io.AddMouseButtonEvent(0, false);
    dw_frame();
    dw_frame();
}

/**
 * @brief Stiskne a pustí klávesu (dva snímky).
 * @param key Klávesa.
 */
static void dw_key(ImGuiKey key)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(key, true);
    dw_frame();
    io.AddKeyEvent(key, false);
    dw_frame();
}

/** @brief Odsune ukazatel myši mimo okna. */
static void dw_mouse_away(void)
{
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    dw_frame();
}

/**
 * @brief Klikne doprostřed obdélníku (čtyři snímky).
 * @param r Obdélník (x0, y0, x1, y1).
 */
static void dw_click_rect(ImVec4 r)
{
    TEST_ASSERT_TRUE(r.z > r.x && r.w > r.y);
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
    dw_frame();
    io.AddMouseButtonEvent(0, true);
    dw_frame();
    io.AddMouseButtonEvent(0, false);
    dw_frame();
    dw_frame();
}

/** @brief Je otevřený nějaký popup nebo modál? */
static bool dw_popup_open(void)
{
    return GImGui->OpenPopupStack.Size > 0;
}

/** @brief Viděl kód kreslený za oknem v některém snímku stisk Esc (sonda pod oknem)? */
static bool s_probe_esc = false;
/** @brief Viděl kód kreslený za oknem v některém snímku stisk Enter? */
static bool s_probe_enter = false;

/** @brief Sonda kláves kreslená za zkoušeným oknem: zapamatuje si stisk Esc a Enter, který viděla. */
static void dw_probe_keys(void)
{
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) s_probe_esc = true;
    if (ImGui::IsKeyPressed(ImGuiKey_Enter, false)) s_probe_enter = true;
}

/** @brief Dočasný adresář testů ukládání (NULL = nezaložen). */
static char *s_tmpdir = NULL;

/**
 * @brief Cesta souboru v dočasném adresáři (adresář založí při prvním volání).
 * @param name Jméno souboru.
 * @return Nová cesta (uvolní volající přes g_free()).
 */
static char *dw_tmp_path(const char *name)
{
    if (!s_tmpdir) s_tmpdir = g_dir_make_tmp("d10a-XXXXXX", NULL);
    TEST_ASSERT_NOT_NULL(s_tmpdir);
    return g_build_filename(s_tmpdir, name, NULL);
}

/** @brief Smaže dočasný adresář testů i se soubory. */
static void dw_tmp_cleanup(void)
{
    if (!s_tmpdir) return;
    GDir *d = g_dir_open(s_tmpdir, 0, NULL);
    if (d) {
        const char *n;
        while ((n = g_dir_read_name(d)) != NULL) {
            char *p = g_build_filename(s_tmpdir, n, NULL);
            g_remove(p);
            g_free(p);
        }
        g_dir_close(d);
    }
    g_rmdir(s_tmpdir);
    g_free(s_tmpdir);
    s_tmpdir = NULL;
}

/** @brief Příprava před testem (rozhraní Unity). */
void setUp(void)
{
    memset(&s_gui, 0, sizeof(s_gui));
    memset(s_mem, 0, sizeof(s_mem));
    s_draw = NULL;
    s_probe_esc = false;
    s_probe_enter = false;
    s_cs_reset_calls = 0;
    s_cs_active_calls = 0;
    s_cs_active_last = false;
    s_disasm_calls = 0;
    s_disasm_slot = -1;
    s_disasm_addr = 0;
    s_bp_calls = 0;
    s_bp_addr = 0;
    g_free(s_clipboard);
    s_clipboard = NULL;
    ui_scale_set_monitor(1.0f);
    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
    dasm_window_test_set_reader(dw_read);
    dasm_window_test_reset();
}

/** @brief Úklid po testu (rozhraní Unity): zruší kontext ImGui, který po sobě nechal neúspěšný test. */
void tearDown(void)
{
    if (ImGui::GetCurrentContext()) dw_context_destroy(ImGui::GetCurrentContext());
    dbg_callstack_test_release();
    dasm_window_test_reset();
    dw_tmp_cleanup();
}

/* ================================================================
 * Callstack
 * ================================================================ */

/** @brief Vykreslí okno Callstack. */
static void dw_draw_cs(void)
{
    bool open = true;
    callstack_window_render(&open);
}

/**
 * @brief Vyplní záznam zásobníku volání.
 * @param e      Záznam.
 * @param call   Adresa instrukce volání.
 * @param target Cíl volání.
 * @param kind   Druh (en_CALLSTACK_ENTRY_KIND).
 * @param cycles Takt CPU při vstupu (identita rámce).
 */
static void dw_cs_entry(st_CALLSTACK_ENTRY *e, uint16_t call, uint16_t target, uint8_t kind, uint64_t cycles)
{
    memset(e, 0, sizeof(*e));
    e->call_site_addr = call;
    e->return_addr = (uint16_t)(call + 3);
    e->target_addr = target;
    e->sp_at_entry = 0x10F0;
    e->kind = kind;
    e->cycles_at_entry = cycles;
}

/** @brief Reset nad neprázdným zásobníkem se nejdřív zeptá; Esc dotaz zruší, Enter potvrdí. */
static void test_cs_reset_asks_when_not_empty(void)
{
    ImGuiContext *ctx = dw_context_create();
    st_CALLSTACK_ENTRY e[3];
    dw_cs_entry(&e[0], 0x1200, 0x1300, CS_KIND_CALL, 100);
    dw_cs_entry(&e[1], 0x1310, 0x1400, CS_KIND_CALL, 200);
    dw_cs_entry(&e[2], 0x1410, 0x0038, CS_KIND_IRQ_IM1, 300);
    dbg_callstack_test_inject(e, 3, true, 0);
    s_draw = dw_draw_cs;
    dw_frames(3);
    dw_click_mark("cs.reset");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_cs_reset_calls, "Reset must ask first");
    dw_key(ImGuiKey_Escape);
    dw_frames(2);
    TEST_ASSERT_EQUAL_INT(0, s_cs_reset_calls);
    dw_click_mark("cs.reset");
    dw_frames(3);
    dw_click_mark("ui.modal_ok");
    dw_frames(2);
    TEST_ASSERT_EQUAL_INT(1, s_cs_reset_calls);
    dw_context_destroy(ctx);
}

/** @brief Reset bez dat (prázdný zásobník, nulové čítače) nuluje hned, bez dotazu. */
static void test_cs_reset_empty_no_question(void)
{
    ImGuiContext *ctx = dw_context_create();
    dbg_callstack_test_inject(NULL, 0, true, 0);
    s_draw = dw_draw_cs;
    dw_frames(3);
    dw_click_mark("cs.reset");
    TEST_ASSERT_EQUAL_INT(1, s_cs_reset_calls);
    TEST_ASSERT_FALSE(dw_popup_open());
    dw_context_destroy(ctx);
}

/** @brief Record zapíná a vypíná záznam v jádře; zapnutí vyprázdní kopii zásobníku (jádro ho nuluje). */
static void test_cs_record_toggle(void)
{
    ImGuiContext *ctx = dw_context_create();
    st_CALLSTACK_ENTRY e[2];
    dw_cs_entry(&e[0], 0x1200, 0x1300, CS_KIND_CALL, 100);
    dw_cs_entry(&e[1], 0x1310, 0x1400, CS_KIND_CALL, 200);
    dbg_callstack_test_inject(e, 2, false, 0);
    s_draw = dw_draw_cs;
    dw_frames(3);
    dw_click_mark("cs.record");
    TEST_ASSERT_EQUAL_INT(1, s_cs_active_calls);
    TEST_ASSERT_TRUE(s_cs_active_last);
    TEST_ASSERT_TRUE(dbg_callstack_test_record_active());
    /* zásobník je prázdný: prázdný stav "zásobník je prázdný" (záznam běží) */
    TEST_ASSERT_EQUAL_STRING("The call stack is empty", ui_table_tool_test_empty_title());
    dw_click_mark("cs.record");
    TEST_ASSERT_EQUAL_INT(2, s_cs_active_calls);
    TEST_ASSERT_FALSE(s_cs_active_last);
    TEST_ASSERT_FALSE(dbg_callstack_test_record_active());
    TEST_ASSERT_EQUAL_STRING("Recording is off", ui_table_tool_test_empty_title());
    dw_context_destroy(ctx);
}

/** @brief Prázdný stav při vypnutém záznamu má tlačítko, které záznam zapne. */
static void test_cs_empty_state_starts_recording(void)
{
    ImGuiContext *ctx = dw_context_create();
    dbg_callstack_test_inject(NULL, 0, false, 0);
    s_draw = dw_draw_cs;
    dw_frames(3);
    TEST_ASSERT_EQUAL_STRING("Recording is off", ui_table_tool_test_empty_title());
    dw_click_mark("cs.empty_action");
    TEST_ASSERT_EQUAL_INT(1, s_cs_active_calls);
    TEST_ASSERT_TRUE(dbg_callstack_test_record_active());
    dw_context_destroy(ctx);
}

/** @brief Štítky Interrupts a Synthetic skryjí své rámce; když nezbude nic, prázdný stav nabídne Show All. */
static void test_cs_kind_chips(void)
{
    ImGuiContext *ctx = dw_context_create();
    st_CALLSTACK_ENTRY e[2];
    dw_cs_entry(&e[0], 0x1200, 0x0038, CS_KIND_IRQ_IM1, 100);
    dw_cs_entry(&e[1], 0x0040, 0x0050, CS_KIND_SYNTHETIC, 200);
    e[1].flags = CS_FLAG_DIVERGENT;
    dbg_callstack_test_inject(e, 2, true, 1);
    s_draw = dw_draw_cs;
    dw_frames(3);
    TEST_ASSERT_TRUE(dbg_callstack_test_kind_shown(0));
    TEST_ASSERT_TRUE(dbg_callstack_test_kind_shown(1));
    dw_click_rect(ui_widgets_test_chip_rect(0));
    TEST_ASSERT_FALSE(dbg_callstack_test_kind_shown(0));
    TEST_ASSERT_TRUE(dbg_callstack_test_kind_shown(1));
    dw_click_rect(ui_widgets_test_chip_rect(1));
    TEST_ASSERT_FALSE(dbg_callstack_test_kind_shown(1));
    dw_mouse_away();
    TEST_ASSERT_EQUAL_STRING("No rows match the filter.", ui_table_tool_test_empty_title());
    dw_click_mark("cs.empty_action");
    TEST_ASSERT_TRUE(dbg_callstack_test_kind_shown(0));
    TEST_ASSERT_TRUE(dbg_callstack_test_kind_shown(1));
    dw_context_destroy(ctx);
}

/** @brief Klik na řádek ho vybere a skočí v hlavním disassembleru na adresu volání; výběr drží rámec, ne pozici. */
static void test_cs_row_click_selects(void)
{
    ImGuiContext *ctx = dw_context_create();
    st_CALLSTACK_ENTRY e[2];
    dw_cs_entry(&e[0], 0x1200, 0x1300, CS_KIND_CALL, 100);
    dw_cs_entry(&e[1], 0x1310, 0x1400, CS_KIND_CALL, 200);
    dbg_callstack_test_inject(e, 2, true, 0);
    s_draw = dw_draw_cs;
    dw_frames(3);
    TEST_ASSERT_EQUAL_INT(-1, dbg_callstack_test_selected_depth());
    dw_click_mark("cs.row0");
    TEST_ASSERT_EQUAL_INT(0, dbg_callstack_test_selected_depth());
    TEST_ASSERT_EQUAL_INT(0, s_disasm_slot);
    TEST_ASSERT_EQUAL_HEX16(0x1310, s_disasm_addr);
    /* do zásobníku přibude rámec: vybraný rámec je teď druhý od vrcholu */
    st_CALLSTACK_ENTRY e3[3];
    e3[0] = e[0];
    e3[1] = e[1];
    dw_cs_entry(&e3[2], 0x1410, 0x1500, CS_KIND_RST, 300);
    dbg_callstack_test_inject(e3, 3, true, 0);
    dw_mouse_away();
    TEST_ASSERT_EQUAL_INT(1, dbg_callstack_test_selected_depth());
    /* rámec ze zásobníku zmizí: výběr se zruší */
    dbg_callstack_test_inject(e, 1, true, 0);
    dw_frames(2);
    TEST_ASSERT_EQUAL_INT(-1, dbg_callstack_test_selected_depth());
    dw_context_destroy(ctx);
}

/** @brief Plný zásobník (256 rámců) a rychlá změna hloubky: vybraný rámec zůstane vybraný, dokud v zásobníku je. */
static void test_cs_256_frames_selection(void)
{
    ImGuiContext *ctx = dw_context_create();
    static st_CALLSTACK_ENTRY e[CALLSTACK_MAX_DEPTH];
    for (int i = 0; i < CALLSTACK_MAX_DEPTH; i++)
        dw_cs_entry(&e[i], (uint16_t)(0x1000 + 4 * i), (uint16_t)(0x2000 + i), (i % 16 == 15) ? CS_KIND_IRQ_IM2 : CS_KIND_CALL, 1000u + (uint64_t)i);
    dbg_callstack_test_inject(e, CALLSTACK_MAX_DEPTH, true, 0);
    s_draw = dw_draw_cs;
    dw_frames(3);
    dw_click_mark("cs.row0");
    TEST_ASSERT_EQUAL_INT(0, dbg_callstack_test_selected_depth());
    /* hloubka kolísá: vybraný (nejmladší) rámec je střídavě uvnitř a venku */
    for (int depth = CALLSTACK_MAX_DEPTH; depth > 0; depth -= 37) {
        dbg_callstack_test_inject(e, depth, true, 0);
        dw_frame();
        if (depth == CALLSTACK_MAX_DEPTH) TEST_ASSERT_EQUAL_INT(0, dbg_callstack_test_selected_depth());
        else TEST_ASSERT_EQUAL_INT(-1, dbg_callstack_test_selected_depth());
    }
    dw_context_destroy(ctx);
}

static void dw_draw_dasm(void);

/** @brief Výpis celého adresového prostoru 0x0000 až 0xFFFF: počet řádků a čas výpisu (zpráva testu). */
static void test_dasm_full_range(void)
{
    ImGuiContext *ctx = dw_context_create();
    s_gui.showDisassemblerWindow = true;
    s_draw = dw_draw_dasm;
    /* každá čtvrtá instrukce je CALL na začátek své stránky: návěští přibývají až k mezi 2048 */
    for (uint32_t a = 0; a + 3 < 0x10000u; a += 16) {
        s_mem[a] = 0xCD;
        s_mem[a + 1] = (uint8_t)(a & 0xFFu);
        s_mem[a + 2] = (uint8_t)(a >> 8);
    }
    dasm_window_test_set_range(0x0000, 0xFFFF);
    dw_frames(2);
    const gint64 t0 = g_get_monotonic_time();
    TEST_ASSERT_TRUE(dasm_window_test_run());
    const gint64 t1 = g_get_monotonic_time();
    dw_frames(2);
    const gint64 t2 = g_get_monotonic_time();
    /* 4096 bloků po 16 bajtech: CALL (3 bajty) a 13 NOP */
    TEST_ASSERT_EQUAL_INT(4096 * 14, dasm_window_test_rows());
    int tone = -1;
    dasm_window_test_status(&tone);
    TEST_ASSERT_EQUAL_INT_MESSAGE(UI_STATUS_WARN, tone, "a listing with more than 2048 labels says so");
    char msg[128];
    snprintf(msg, sizeof(msg), "full range: run %.1f ms, two frames %.1f ms", (double)(t1 - t0) / 1000.0, (double)(t2 - t1) / 1000.0);
    TEST_MESSAGE(msg);
    dw_context_destroy(ctx);
}

/** @brief Divergences otevře dialog nad oknem; Esc ho zavře a okno pod ním klávesu nedostane. */
static void test_cs_divergences_dialog(void)
{
    ImGuiContext *ctx = dw_context_create();
    dbg_callstack_test_inject(NULL, 0, true, 2);
    s_draw = []() {
        dw_draw_cs();
        dw_probe_keys();
    };
    dw_frames(3);
    dw_click_mark("cs.diverg");
    TEST_ASSERT_TRUE(dw_popup_open());
    dw_key(ImGuiKey_Escape);
    dw_frames(1);
    TEST_ASSERT_FALSE(dw_popup_open());
    TEST_ASSERT_FALSE_MESSAGE(s_probe_esc, "Esc that closed the dialog must not reach the code below");
    dw_context_destroy(ctx);
}

/**
 * @brief Ověří, že modál s daným jménem leží na středu okna Callstack (do 2 px v obou osách).
 * @param modal_name Jméno modálu včetně "###id".
 * @param what       Popis pro zprávu.
 */
static void dw_assert_modal_centered_on_cs(const char *modal_name, const char *what)
{
    ImGuiWindow *cs = ImGui::FindWindowByName("###callstack_window");
    ImGuiWindow *m = ImGui::FindWindowByName(modal_name);
    TEST_ASSERT_NOT_NULL(cs);
    TEST_ASSERT_NOT_NULL_MESSAGE(m, what);
    const ImVec2 cc(cs->Pos.x + cs->Size.x * 0.5f, cs->Pos.y + cs->Size.y * 0.5f);
    const ImVec2 mc(m->Pos.x + m->Size.x * 0.5f, m->Pos.y + m->Size.y * 0.5f);
    char msg[160];
    snprintf(msg, sizeof(msg), "%s: modal center %.0f,%.0f, window center %.0f,%.0f", what, mc.x, mc.y, cc.x, cc.y);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(2.0f, cc.x, mc.x, msg);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(2.0f, cc.y, mc.y, msg);
}

/**
 * @brief Dialog Divergences i dotaz Reset leží na středu okna Callstack, i když okno není uprostřed obrazovky.
 *
 * Zkouška 10a ukázala dialog Divergences posunutý nahoru přes titulek okna,
 * zatímco dotaz Reset byl na středu.
 */
static void test_cs_modals_centered_on_window(void)
{
    ImGuiContext *ctx = dw_context_create();
    st_CALLSTACK_ENTRY e[1];
    dw_cs_entry(&e[0], 0x1200, 0x1300, CS_KIND_CALL, 100);
    dbg_callstack_test_inject(e, 1, true, 2);
    s_draw = dw_draw_cs;
    dw_frames(2);
    ImGui::SetWindowPos("###callstack_window", ImVec2(60.0f, 90.0f));
    dw_frames(2);
    dw_click_mark("cs.diverg");
    dw_frames(4);
    char name[160];
    snprintf(name, sizeof(name), "%s###cs_diverg_modal", "Divergence Events");
    dw_assert_modal_centered_on_cs(name, "Divergences dialog");
    dw_key(ImGuiKey_Escape);
    dw_frames(2);
    dw_click_mark("cs.reset");
    dw_frames(4);
    dw_assert_modal_centered_on_cs("Reset Callstack?###cs_confirm_reset", "Reset question");
    dw_key(ImGuiKey_Escape);
    dw_frames(2);
    dw_context_destroy(ctx);
}

/* ================================================================
 * Disassembler
 * ================================================================ */

/** @brief Vykreslí okno Disassembler (viditelnost řídí s_gui.showDisassemblerWindow, otevře ho test). */
static void dw_draw_dasm(void)
{
    dasm_window_render();
}

/** @brief Vykreslí okno Disassembler a za ním sondu kláves. */
static void dw_draw_dasm_probe(void)
{
    dasm_window_render();
    dw_probe_keys();
}

/**
 * @brief Otevře okno Disassembler, vypíše rozsah tlačítkem Disassemble a vrátí kontext.
 * @param from Počáteční adresa.
 * @param to   Koncová adresa.
 * @return Kontext ImGui (ruší ho dw_context_destroy()).
 */
static ImGuiContext *dw_dasm_listed(uint16_t from, uint16_t to)
{
    ImGuiContext *ctx = dw_context_create();
    s_gui.showDisassemblerWindow = true;
    s_draw = dw_draw_dasm;
    dasm_window_test_set_range(from, to);
    dw_frames(3);
    dw_click_mark("dasm.run");
    TEST_ASSERT_EQUAL_INT((int)to - (int)from + 1, dasm_window_test_rows());
    return ctx;
}

/** @brief Bez výpisu ukáže okno prázdný stav s tlačítkem Disassemble; Copy a Save... jsou zakázané. */
static void test_dasm_empty_state(void)
{
    ImGuiContext *ctx = dw_context_create();
    s_gui.showDisassemblerWindow = true;
    s_draw = dw_draw_dasm;
    dasm_window_test_set_range(0x0000, 0x0007);
    dw_frames(3);
    TEST_ASSERT_EQUAL_STRING("Nothing disassembled yet", ui_table_tool_test_empty_title());
    dw_click_mark("dasm.copy");
    TEST_ASSERT_NULL(s_clipboard);
    dw_click_mark("dasm.empty_run");
    TEST_ASSERT_EQUAL_INT(8, dasm_window_test_rows());
    dw_context_destroy(ctx);
}

/**
 * @brief Počty ve stavovém řádku mají tvar "Popisek: N" (projekt nemá ngettext, "1 warnings" je chyba).
 *
 * 16 nul = 16 instrukcí NOP bez návěští a bez varování.
 */
static void test_dasm_status_counts_label_form(void)
{
    memset(s_mem, 0, 0x20);
    ImGuiContext *ctx = dw_dasm_listed(0x0000, 0x000F);
    dw_frames(1);
    const char *left = ui_table_tool_test_statusline_left();
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(left, "Instructions: 16"), left);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(left, "Automatic labels: 0"), left);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(left, "Warnings: 0"), left);
    TEST_ASSERT_NULL_MESSAGE(strstr(left, " warnings"), left);
    dw_context_destroy(ctx);
}

/** @brief Změna To nebo štítku ukáže pruh upozornění; Refresh vypíše rozsah z polí a pruh zmizí (V148). */
static void test_dasm_notice_and_refresh(void)
{
    ImGuiContext *ctx = dw_dasm_listed(0x0000, 0x000F);
    TEST_ASSERT_FALSE(dasm_window_test_notice_shown());
    dasm_window_test_set_range(0x0000, 0x00FF);
    dw_frames(2);
    TEST_ASSERT_TRUE(dasm_window_test_notice_shown());
    dw_click_mark("ui.notice_action");
    dw_frames(1);
    TEST_ASSERT_FALSE(dasm_window_test_notice_shown());
    TEST_ASSERT_EQUAL_INT(256, dasm_window_test_rows());
    dasm_window_test_set_sources(true, false);
    dw_frames(2);
    TEST_ASSERT_TRUE(dasm_window_test_notice_shown());
    dasm_window_test_set_sources(false, false);
    dw_frames(2);
    TEST_ASSERT_FALSE(dasm_window_test_notice_shown());
    dw_context_destroy(ctx);
}

/** @brief From > To: Disassemble výpis nezmění a ohlásí chybu ve stavovém řádku (V152). */
static void test_dasm_invalid_range(void)
{
    ImGuiContext *ctx = dw_dasm_listed(0x0000, 0x000F);
    dasm_window_test_set_range(0x0100, 0x0010);
    dw_frames(2);
    dw_click_mark("dasm.run");
    TEST_ASSERT_EQUAL_INT(16, dasm_window_test_rows());
    int tone = -1;
    const char *msg = dasm_window_test_status(&tone);
    TEST_ASSERT_EQUAL_INT(UI_STATUS_ERROR, tone);
    TEST_ASSERT_NOT_NULL(strstr(msg, "From"));
    dw_context_destroy(ctx);
}

/** @brief Copy po změně To bez obnovy výpisu vloží do schránky vypsaný rozsah, ne rozsah z polí (V149). */
static void test_dasm_copy_exports_shown_listing(void)
{
    ImGuiContext *ctx = dw_context_create();
    s_gui.showDisassemblerWindow = true;
    s_draw = dw_draw_dasm;
    dasm_window_test_set_range(0x0000, 0x000F);
    dw_frames(2);
    dasm_window_test_run();
    dw_frames(2);
    dasm_window_test_set_range(0x0000, 0x00FF);
    dw_frames(2);
    dw_click_mark("dasm.copy");
    TEST_ASSERT_NOT_NULL(s_clipboard);
    TEST_ASSERT_EQUAL_INT_MESSAGE(16, dw_count(s_clipboard, "nop"), "Copy must export the shown listing (0x0000-0x000F)");
    int tone = -1;
    dasm_window_test_status(&tone);
    TEST_ASSERT_EQUAL_INT(UI_STATUS_OK, tone);
    dw_context_destroy(ctx);
}

/**
 * @brief Přečte soubor celý.
 * @param path Cesta.
 * @return Obsah (uvolní volající přes g_free()); NULL = soubor nejde přečíst.
 */
static char *dw_read_file(const char *path)
{
    char *data = NULL;
    if (!g_file_get_contents(path, &data, NULL, NULL)) return NULL;
    return data;
}

/** @brief Save s cestou ".txt" uloží vypsaný výpis pod tímtéž jménem; Enter v modálu uloží a dál neprojde (V149, V150). */
static void test_dasm_save_keeps_extension_enter(void)
{
    ImGuiContext *ctx = dw_dasm_listed(0x0000, 0x000F);
    s_draw = dw_draw_dasm_probe;
    char *path = dw_tmp_path("listing.txt");
    char *wrong = dw_tmp_path("listing.asm");
    dasm_window_test_set_save_path(path);
    dasm_window_test_set_range(0x0000, 0x00FF); /* pole se změnila, výpis ne */
    dw_frames(2);
    dw_click_mark("dasm.save");
    TEST_ASSERT_TRUE(dasm_window_test_save_open());
    s_probe_enter = false;
    dw_key(ImGuiKey_Enter);
    dw_frames(2);
    TEST_ASSERT_FALSE(dasm_window_test_save_open());
    TEST_ASSERT_FALSE_MESSAGE(s_probe_enter, "Enter that saved must not reach the code below");
    TEST_ASSERT_TRUE_MESSAGE(g_file_test(path, G_FILE_TEST_EXISTS), path);
    TEST_ASSERT_FALSE(g_file_test(wrong, G_FILE_TEST_EXISTS));
    char *data = dw_read_file(path);
    TEST_ASSERT_EQUAL_INT_MESSAGE(16, dw_count(data, "nop"), "Save must write the shown listing (0x0000-0x000F)");
    g_free(data);
    g_free(path);
    g_free(wrong);
    dw_context_destroy(ctx);
}

/** @brief Jméno bez přípony dostane příponu dialektu (".s" u sdcc-asz80). */
static void test_dasm_save_adds_extension(void)
{
    ImGuiContext *ctx = dw_dasm_listed(0x0000, 0x0003);
    char *path = dw_tmp_path("listing");
    char *with_ext = dw_tmp_path("listing.s");
    dasm_window_test_set_save_path(path);
    dasm_window_test_set_dialect(2);
    dw_frames(1);
    dw_click_mark("dasm.save");
    dw_click_mark("dasm.save_confirm");
    TEST_ASSERT_TRUE_MESSAGE(g_file_test(with_ext, G_FILE_TEST_EXISTS), with_ext);
    TEST_ASSERT_EQUAL_STRING(with_ext, dasm_window_test_save_path());
    g_free(path);
    g_free(with_ext);
    dw_context_destroy(ctx);
}

/** @brief Esc zavře modál uložení, nic neuloží a do okna pod modálem ani za ním neprojde. */
static void test_dasm_save_esc(void)
{
    ImGuiContext *ctx = dw_dasm_listed(0x0000, 0x0003);
    s_draw = dw_draw_dasm_probe;
    char *path = dw_tmp_path("esc.asm");
    dasm_window_test_set_save_path(path);
    dw_frames(1);
    dw_click_mark("dasm.save");
    TEST_ASSERT_TRUE(dasm_window_test_save_open());
    s_probe_esc = false;
    dw_key(ImGuiKey_Escape);
    dw_frames(2);
    TEST_ASSERT_FALSE(dasm_window_test_save_open());
    TEST_ASSERT_TRUE(s_gui.showDisassemblerWindow);
    TEST_ASSERT_FALSE_MESSAGE(s_probe_esc, "Esc that closed the modal must not reach the code below");
    TEST_ASSERT_FALSE(g_file_test(path, G_FILE_TEST_EXISTS));
    g_free(path);
    dw_context_destroy(ctx);
}

/** @brief Ručně zapsaná cesta k existujícímu souboru se nejdřív zeptá; Esc dotaz zruší a soubor zůstane (V151). */
static void test_dasm_save_asks_before_overwrite(void)
{
    ImGuiContext *ctx = dw_dasm_listed(0x0000, 0x0003);
    char *path = dw_tmp_path("old.asm");
    TEST_ASSERT_TRUE(g_file_set_contents(path, "keep", -1, NULL));
    dasm_window_test_set_save_path(path);
    dw_frames(1);
    dw_click_mark("dasm.save");
    dw_click_mark("dasm.save_confirm");
    char *data = dw_read_file(path);
    TEST_ASSERT_EQUAL_STRING("keep", data);
    g_free(data);
    dw_key(ImGuiKey_Escape);
    dw_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(dasm_window_test_save_open(), "Esc in the question keeps the save modal open");
    data = dw_read_file(path);
    TEST_ASSERT_EQUAL_STRING("keep", data);
    g_free(data);
    dw_click_mark("dasm.save_confirm");
    dw_frames(3);
    dw_click_mark("ui.modal_ok");
    dw_frames(2);
    TEST_ASSERT_FALSE(dasm_window_test_save_open());
    data = dw_read_file(path);
    TEST_ASSERT_EQUAL_INT(4, dw_count(data, "nop"));
    g_free(data);
    g_free(path);
    dw_context_destroy(ctx);
}

/* ================================================================
 * Logika
 * ================================================================ */

/** @brief Přípona, kterou uživatel zvolil, se nemění; doplní se jen jméno bez přípony (V150). */
static void test_dasm_path_default_ext(void)
{
    char p[64];
    snprintf(p, sizeof(p), "out/listing.txt");
    TEST_ASSERT_TRUE(dasm_path_default_ext(p, sizeof(p), ".asm"));
    TEST_ASSERT_EQUAL_STRING("out/listing.txt", p);
    snprintf(p, sizeof(p), "C:\\work\\rom.ASM");
    TEST_ASSERT_TRUE(dasm_path_default_ext(p, sizeof(p), ".s"));
    TEST_ASSERT_EQUAL_STRING("C:\\work\\rom.ASM", p);
    snprintf(p, sizeof(p), "dir.v2/listing");
    TEST_ASSERT_TRUE(dasm_path_default_ext(p, sizeof(p), ".asm"));
    TEST_ASSERT_EQUAL_STRING("dir.v2/listing.asm", p);
    snprintf(p, sizeof(p), "disasm.");
    TEST_ASSERT_TRUE(dasm_path_default_ext(p, sizeof(p), ".s"));
    TEST_ASSERT_EQUAL_STRING("disasm.s", p);
    snprintf(p, sizeof(p), "dir/.profile");
    TEST_ASSERT_TRUE(dasm_path_default_ext(p, sizeof(p), ".asm"));
    TEST_ASSERT_EQUAL_STRING("dir/.profile.asm", p);
    p[0] = '\0';
    TEST_ASSERT_FALSE(dasm_path_default_ext(p, sizeof(p), ".asm"));
    TEST_ASSERT_EQUAL_STRING("", p);
    char small[8];
    snprintf(small, sizeof(small), "abcdef");
    TEST_ASSERT_FALSE(dasm_path_default_ext(small, sizeof(small), ".asm"));
    TEST_ASSERT_EQUAL_STRING("abcdef", small);
}

/** @brief Porovnání polí s vypsaným výpisem: rozsah a zdroje zvlášť, bez výpisu nic. */
static void test_dasm_listing_changes(void)
{
    st_DASM_LISTING_PARAMS shown = {0x1200, 0x12FF, false, false};
    st_DASM_LISTING_PARAMS f = shown;
    TEST_ASSERT_EQUAL_UINT(DASM_CHANGED_NONE, dasm_listing_changes(&shown, &f));
    f.to = 0x13FF;
    TEST_ASSERT_EQUAL_UINT(DASM_CHANGED_RANGE, dasm_listing_changes(&shown, &f));
    f.use_symdb = true;
    TEST_ASSERT_EQUAL_UINT(DASM_CHANGED_RANGE | DASM_CHANGED_SOURCES, dasm_listing_changes(&shown, &f));
    f = shown;
    f.use_cdl = true;
    TEST_ASSERT_EQUAL_UINT(DASM_CHANGED_SOURCES, dasm_listing_changes(&shown, &f));
    f = shown;
    f.from = 0x1100;
    TEST_ASSERT_EQUAL_UINT(DASM_CHANGED_RANGE, dasm_listing_changes(&shown, &f));
    TEST_ASSERT_EQUAL_UINT(DASM_CHANGED_NONE, dasm_listing_changes(NULL, &f));
}

/** @brief Vstup testu (rozhraní mztest). */
int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_dasm_path_default_ext);
    RUN_TEST(test_dasm_listing_changes);
    RUN_TEST(test_cs_reset_asks_when_not_empty);
    RUN_TEST(test_cs_reset_empty_no_question);
    RUN_TEST(test_cs_record_toggle);
    RUN_TEST(test_cs_empty_state_starts_recording);
    RUN_TEST(test_cs_kind_chips);
    RUN_TEST(test_cs_row_click_selects);
    RUN_TEST(test_cs_divergences_dialog);
    RUN_TEST(test_cs_modals_centered_on_window);
    RUN_TEST(test_cs_256_frames_selection);
    RUN_TEST(test_dasm_full_range);
    RUN_TEST(test_dasm_empty_state);
    RUN_TEST(test_dasm_status_counts_label_form);
    RUN_TEST(test_dasm_notice_and_refresh);
    RUN_TEST(test_dasm_invalid_range);
    RUN_TEST(test_dasm_copy_exports_shown_listing);
    RUN_TEST(test_dasm_save_keeps_extension_enter);
    RUN_TEST(test_dasm_save_adds_extension);
    RUN_TEST(test_dasm_save_esc);
    RUN_TEST(test_dasm_save_asks_before_overwrite);
    const int rc = UNITY_END();
    mztest_teardown();
    return rc;
}
