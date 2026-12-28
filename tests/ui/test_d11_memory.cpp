/**
 * @file   test_d11_memory.cpp
 * @brief  Testy oken Memory Browser, Memory Diff, Char Inserter a Memory Heatmap (dávka 11) bez okna systému.
 *
 * Bez okna SDL a bez rendereru: kontext ImGui jen počítá rozvržení. Myš
 * a klávesy se vkládají do fronty událostí ImGui; polohy prvků se berou ze
 * značek ui_test_mark(). Regiony paměti, čtení a heatmapa jsou skutečné
 * (jádro emulátoru); pomocné funkce fronty dbgapi a skoky do jiných oken
 * nahrazují stuby tohoto souboru. Testy S31 volají práci se souborem
 * Memory Browseru (Save BIN, Load BIN) a exportu Memory Diff s cestou
 * s diakritikou v locale emulátoru i "C".
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include <glib.h>
#include <glib/gstdio.h>
#include <libintl.h>    /* setlocale = libintl_setlocale, stejně jako i18n_init() (testy S31) */
#include <locale.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "libs/igfd/ImGuiFileDialog.h"

extern "C" {
#include "mztest.h"
#include "unity.h"
}

#include "baseui/baseui_tools.h"
#include "libs/cfgfile/cfgelement.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgroot.h"
#include "ui-imgui/debugger/heatmap/mhmap_window.h"
#include "ui-imgui/debugger/heatmap/mhmap_window_state.h"
#include "ui-imgui/debugger/heatmap/mhmap_window_grid.h"
#include "debugger/debugger.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "emulator/debugger/dbgapi_cmdrq.h"
#include "emulator/debugger/dbgapi_emu.h"
#include "emulator/debugger/dbgapi_regions.h"
#include "hw-generic/memory/memory.h"
#include "mzarch/mz800/memory/mz800_memory.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/membrowser/membrowser_fileio.h"
#include "ui-imgui/debugger/membrowser/membrowser_fill_dialog.h"
#include "ui-imgui/debugger/membrowser/membrowser_hexview.h"
#include "ui-imgui/debugger/membrowser/membrowser_layers.h"
#include "ui-imgui/debugger/membrowser/membrowser_regions.h"
#include "ui-imgui/debugger/membrowser/membrowser_status.h"
#include "ui-imgui/debugger/membrowser/membrowser_annotations.h"
#include "ui-imgui/debugger/membrowser/membrowser_edited.h"
#include "ui-imgui/debugger/membrowser/membrowser_undo.h"
#include "ui-imgui/debugger/dbgapi_helpers.h"
#include "ui-imgui/debugger/memmap/memmap_window.h"
#include "ui-imgui/debugger/ramlog_window/ramlog_window.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#include "ui-imgui/debugger/membrowser/membrowser_char_inserter.h"
#include "ui-imgui/debugger/membrowser/membrowser_diff_window.h"
#include "ui-imgui/debugger/membrowser/membrowser_state.h"
#include "ui-imgui/debugger/membrowser/membrowser_window.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"

/** @brief UI globál, který jinak vytváří sdlapp_imgui_video.cpp. */
/** @brief Jméno okna Memory Heatmap pro ImGui (ID z mhmap_window_render()). */
#define MT_HM_WIN "###Memory Heatmap##mhmap_main##Memory Heatmap##mhmap_main"

static MyImGui s_gui;
MyImGui *g_gui = &s_gui;

/* ================================================================
 * Stuby pomocných funkcí fronty dbgapi a skoků do jiných oken
 * ================================================================ */

/** @brief Počet volání stubů, které by v aplikaci šly do fronty dbgapi nebo do jiného okna. */
static int s_stub_calls = 0;

/* Poslední zápis v historii kroku zpět (kontextová nabídka Memory Browseru, E5). */
extern "C" bool dbg_ui_step_back_available(const char **why) { if (why) *why = ""; return false; }
extern "C" bool dbg_ui_last_write(uint16_t addr, bool seek) { (void)addr; (void)seek; return false; }
extern "C" bool dbg_ui_freeze_add(int region_kind, int sub_id, uint32_t offset, uint8_t value)
{
    (void)region_kind;
    (void)sub_id;
    (void)offset;
    (void)value;
    s_stub_calls++;
    return true;
}
extern "C" bool dbg_ui_freeze_remove(int region_kind, int sub_id, uint32_t offset)
{
    (void)region_kind;
    (void)sub_id;
    (void)offset;
    s_stub_calls++;
    return true;
}
/** @brief Volání heatmapy do fronty dbgapi (stuby níž): počty a poslední parametr. */
static struct
{
    int set_mode;     /**< počet dbg_ui_mhmap_set_mode() */
    int last_mode;    /**< parametr posledního dbg_ui_mhmap_set_mode() */
    int reset;        /**< počet dbg_ui_mhmap_reset() */
    int reset_region; /**< počet dbg_ui_mhmap_reset_region() */
    int last_region;  /**< parametr posledního dbg_ui_mhmap_reset_region() */
    int merge;        /**< počet dbg_ui_mhmap_merge() */
} s_mh_calls;

extern "C" bool dbg_ui_mhmap_set_mode(int mode)
{
    s_mh_calls.set_mode++;
    s_mh_calls.last_mode = mode;
    s_stub_calls++;
    return true;
}
extern "C" bool dbg_ui_mhmap_reset(void)
{
    s_mh_calls.reset++;
    s_stub_calls++;
    return true;
}
extern "C" bool dbg_ui_mhmap_reset_region(uint32_t region_index)
{
    s_mh_calls.reset_region++;
    s_mh_calls.last_region = (int)region_index;
    s_stub_calls++;
    return true;
}
extern "C" bool dbg_ui_mhmap_merge(const struct st_MHMAP *src, unsigned op)
{
    (void)src;
    (void)op;
    s_mh_calls.merge++;
    s_stub_calls++;
    return true;
}
/** @brief Počet skoků do okna Memory Map (položka Show in Memory Map). */
static int s_memmap_calls = 0;

void memmap_window_request_focus_at(unsigned addr)
{
    (void)addr;
    s_memmap_calls++;
}
void ramlog_window_query_region(int region_kind, int sub_id, uint32_t offset)
{
    (void)region_kind;
    (void)sub_id;
    (void)offset;
    s_stub_calls++;
}
bool ramlog_window_region_supported(int region_kind)
{
    (void)region_kind;
    return false;
}

/**
 * @brief Stub skoku do okna PCG Editor (položka Show in PCG Editor; okno je jen v mz1500emu).
 *
 * Skutečné okno (pcg_window.cpp, tělo pcg_view_ui.cpp) do tohoto testu nepatří; skok
 * do těla ověřuje test ui-pcg-window.
 */
extern "C" void pcg_window_focus_char(unsigned code)
{
    (void)code;
    s_stub_calls++;
}

/** @brief Stub přípravy souborového dialogu (skutečná je v ui-imgui/filechooser). */
void imgui_filechooser_prepare_config(baseui_fchooser_category_t cat, IGFD::FileDialogConfig &config)
{
    (void)cat;
    (void)config;
}

/** @brief Neproporcionální písmo (v aplikaci ho vrací myimgui.cpp). */
ImFont *myimgui_get_monospace_font(void)
{
    return ui_font_mono();
}

/* ================================================================
 * Kontext ImGui a vstup
 * ================================================================ */

/**
 * @brief Vytvoří kontext ImGui bez okna a bez rendereru s písmy aplikace.
 * @return Vytvořený kontext (je aktuální); ruší ho mt_context_destroy().
 */
static ImGuiContext *mt_context_create(void)
{
    ImGuiContext *ctx = ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = NULL;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard; /* jako aplikace (myimgui.cpp): Esc zavírá nabídky a rolety */
    io.DisplaySize = ImVec2(2400.0f, 1600.0f);
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    ui_fonts_load(io.Fonts, MZTEST_UI_RES_DIR);
    ui_scale_apply_to_imgui();
    return ctx;
}

/**
 * @brief Zruší kontext z mt_context_create().
 * @param ctx Kontext.
 */
static void mt_context_destroy(ImGuiContext *ctx)
{
    for (ImTextureData *tex : ImGui::GetPlatformIO().Textures) {
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
    ui_fonts_load(NULL, NULL);
    /* okna systému z mt_viewports_enable() (náhradní, bez skutečných oken) */
    if (ImGui::GetIO().BackendFlags & ImGuiBackendFlags_PlatformHasViewports) {
        ImGui::DestroyPlatformWindows();
        ImGui::GetMainViewport()->PlatformHandle = NULL;
    }
    ImGui::DestroyContext(ctx);
}

/**
 * @brief Poloha hlavní instance Memory Browseru, kterou mt_frame() vnucuje každý snímek.
 *
 * Výchozí (10, 10) leží v hlavním viewportu; test s okny systému
 * (mt_viewports_enable()) okno posune mimo hlavní okno, aby dostalo
 * vlastní viewport jako v aplikaci.
 */
static ImVec2 s_mb_main_pos(10.0f, 10.0f);
/** @brief true = mt_frame() polohu hlavní instance nevnucuje (test S20 sleduje, kam okno posune samo). */
static bool s_mb_main_pos_free = false;

/** @brief Jeden snímek: okna dávky v pořadí z main_window.cpp, každé na pevném místě (nepřekrývají se). */
static void mt_frame(void)
{
    ImGui::NewFrame();
    if (!s_mb_main_pos_free) ImGui::SetWindowPos("###mb_main", s_mb_main_pos);
    ImGui::SetWindowPos("###mb_2", ImVec2(10.0f, 800.0f));
    ImGui::SetWindowPos("###mb_char_inserter", ImVec2(1500.0f, 10.0f));
    ImGui::SetWindowPos("###mb_diff_main", ImVec2(1300.0f, 800.0f));
    ImGui::SetWindowPos(MT_HM_WIN, ImVec2(20.0f, 20.0f));
    if (s_gui.showMemoryBrowserWindow) membrowser_window_render(&s_gui.showMemoryBrowserWindow);
    membrowser_window_render_all_secondary();
    if (s_gui.showMemoryDiffWindow) membrowser_diff_window_render(&s_gui.showMemoryDiffWindow);
    membrowser_char_inserter_render();
    if (s_gui.showMemoryHeatmapWindow) mhmap_window_render(&s_gui.showMemoryHeatmapWindow);
    ImGui::EndFrame();
    /* s okny systému (mt_viewports_enable()) ImGui žádá obsluhu viewportů po každém snímku */
    if (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable) ImGui::UpdatePlatformWindows();
}

/** @brief Náhradní okno systému: nic nevytváří, poloha a velikost zůstanou ve viewportu. */
static void mt_vp_noop(ImGuiViewport *vp)
{
    (void)vp;
}
/** @brief Náhradní okno systému: poloha = poloha viewportu. */
static ImVec2 mt_vp_get_pos(ImGuiViewport *vp)
{
    return vp->Pos;
}
/** @brief Náhradní okno systému: velikost = velikost viewportu. */
static ImVec2 mt_vp_get_size(ImGuiViewport *vp)
{
    return vp->Size;
}
/** @brief Náhradní okno systému: nastavení polohy nebo velikosti nic nedělá (ImGui hodnotu drží ve viewportu). */
static void mt_vp_set_vec(ImGuiViewport *vp, ImVec2 v)
{
    (void)vp;
    (void)v;
}
/** @brief Náhradní okno systému: titulek se zahodí (ImGui obsluhu volá bez kontroly NULL). */
static void mt_vp_set_title(ImGuiViewport *vp, const char *title)
{
    (void)vp;
    (void)title;
}

/**
 * @brief Zapne v testovacím kontextu okna systému (multi-viewport) jako v aplikaci (myimgui.cpp).
 *
 * Obsluha oken systému jsou náhradní funkce bez skutečných oken; jeden
 * monitor 6000 x 2000 px. Hlavní instanci Memory Browseru posune na
 * (2600, 100), tedy mimo hlavní viewport (2400 x 1600), takže dostane
 * vlastní viewport jako okno nástroje v aplikaci. Pořadí viewportů na
 * ploše test neřeší: platí, že okno ImGui leží nad jiným jen tehdy, když
 * je ve stejném viewportu (v jednom okně systému) a ImGui ho kreslí
 * později, nebo v okně systému, které je nahoře.
 *
 * @pre Před prvním snímkem kontextu (ImGui jinak hlásí ztrátu .ini).
 * @post Kontext má ViewportsEnable; mt_frame() volá UpdatePlatformWindows().
 *       tearDown() vrátí polohu okna; kontext se ruší s okny.
 */
static void mt_viewports_enable(void)
{
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
    io.BackendFlags |= ImGuiBackendFlags_PlatformHasViewports | ImGuiBackendFlags_RendererHasViewports;
    ImGuiPlatformIO &pio = ImGui::GetPlatformIO();
    pio.Platform_CreateWindow = mt_vp_noop;
    pio.Platform_DestroyWindow = mt_vp_noop;
    pio.Platform_ShowWindow = mt_vp_noop;
    pio.Platform_GetWindowPos = mt_vp_get_pos;
    pio.Platform_SetWindowPos = mt_vp_set_vec;
    pio.Platform_GetWindowSize = mt_vp_get_size;
    pio.Platform_SetWindowSize = mt_vp_set_vec;
    pio.Platform_SetWindowTitle = mt_vp_set_title;
    ImGuiPlatformMonitor mon;
    mon.MainPos = mon.WorkPos = ImVec2(0.0f, 0.0f);
    mon.MainSize = mon.WorkSize = ImVec2(6000.0f, 2000.0f);
    mon.DpiScale = 1.0f;
    pio.Monitors.resize(0);
    pio.Monitors.push_back(mon);
    ImGui::GetMainViewport()->PlatformHandle = (void *)&s_mb_main_pos;
    s_mb_main_pos = ImVec2(2600.0f, 100.0f);
}

/**
 * @brief Několik snímků po sobě.
 * @param n Počet snímků.
 */
static void mt_frames(int n)
{
    for (int i = 0; i < n; i++) mt_frame();
}

/** @brief Odsune ukazatel myši mimo okna. */
static void mt_mouse_away(void)
{
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    mt_frame();
}

/**
 * @brief Klikne levým tlačítkem do bodu (čtyři snímky), pak odsune myš.
 * @param x Vodorovně v px obrazovky.
 * @param y Svisle v px obrazovky.
 */
static void mt_click_at(float x, float y)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(x, y);
    mt_frame();
    io.AddMouseButtonEvent(0, true);
    mt_frame();
    io.AddMouseButtonEvent(0, false);
    mt_frame();
    mt_frame();
    mt_mouse_away();
}

/**
 * @brief Klikne na prvek označený ui_test_mark().
 * @param mark Jméno značky.
 */
static void mt_click_mark(const char *mark)
{
    const ImVec4 r = ui_test_rect(mark);
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, mark);
    mt_click_at((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
}

static void mt_hover_mark(const char *mark);
static bool mt_popup_named(const char *part);

/* ================================================================
 * Hlídání zápisu do uvolněné paměti
 * ================================================================
 * Nástroj pro odhalení zápisu do uvolněné paměti (AddressSanitizer) GCC pro
 * MinGW nemá. Test proto nahrazuje globální operator delete: v karanténě
 * (s_quarantine) blok neuvolní, přepíše ho hlídacím vzorem a zapamatuje si
 * ho. Zápis do uvolněného objektu vzor poruší. Bloky alokuje malloc
 * a velikost bere _msize(), takže se smí míchat s new a delete knihovny
 * libstdc++ (ta také volá malloc a free).
 */

#include <malloc.h>
#include <new>

/**
 * @brief Hlídací vzor uvolněného bloku.
 *
 * Nula, ne 0xDD: s nenulovým vzorem by strlen() vzoru hledání smazané
 * instance přečetl i za konec bloku a zpětné volání by pak (vzor "plný")
 * nezapsalo nic, takže by zápis po uvolnění nebyl vidět.
 */
#define MT_POISON 0x00
/** @brief Největší počet bloků v karanténě. */
#define MT_QUARANTINE_MAX 64

/** @brief true = operator delete bloky drží v karanténě místo uvolnění. */
static bool s_quarantine = false;
/* Užitečná velikost bloku z malloc: _msize() je jen v MSVCRT/UCRT (Windows),
 * glibc má malloc_usable_size() (může vrátit víc než požadovanou velikost;
 * celý blok patří volajícímu, přepsat ho vzorem je tedy v pořádku). */
#ifdef _WIN32
#define MT_BLOCK_SIZE(p) _msize(p)
#else
#include <malloc.h>
#define MT_BLOCK_SIZE(p) malloc_usable_size(p)
#endif

/** @brief Bloky v karanténě. */
static void *s_q_blocks[MT_QUARANTINE_MAX];
/** @brief Velikosti bloků v karanténě (_msize). */
static size_t s_q_sizes[MT_QUARANTINE_MAX];
/** @brief Počet bloků v karanténě. */
static int s_q_count = 0;

/**
 * @brief Uvolní blok, nebo ho v karanténě přepíše vzorem a zapamatuje.
 * @param p Blok z malloc (operator new tohoto souboru nebo knihovny).
 */
static void mt_release(void *p)
{
    if (!p) return;
    if (s_quarantine && s_q_count < MT_QUARANTINE_MAX) {
        const size_t n = MT_BLOCK_SIZE(p);
        memset(p, MT_POISON, n);
        s_q_blocks[s_q_count] = p;
        s_q_sizes[s_q_count] = n;
        s_q_count++;
        return;
    }
    free(p);
}

void *operator new(size_t n)
{
    void *p = malloc(n ? n : 1);
    if (!p) throw std::bad_alloc();
    return p;
}
void *operator new[](size_t n)
{
    return operator new(n);
}
void *operator new(size_t n, const std::nothrow_t &) noexcept
{
    return malloc(n ? n : 1);
}
void *operator new[](size_t n, const std::nothrow_t &) noexcept
{
    return malloc(n ? n : 1);
}
void operator delete(void *p) noexcept { mt_release(p); }
void operator delete[](void *p) noexcept { mt_release(p); }
void operator delete(void *p, size_t) noexcept { mt_release(p); }
void operator delete[](void *p, size_t) noexcept { mt_release(p); }
void operator delete(void *p, const std::nothrow_t &) noexcept { mt_release(p); }
void operator delete[](void *p, const std::nothrow_t &) noexcept { mt_release(p); }

/**
 * @brief Počet bajtů v karanténě, které už nenesou hlídací vzor (zápis po uvolnění).
 * @return 0 = do uvolněné paměti nikdo nezapsal.
 */
static size_t mt_quarantine_damage(void)
{
    size_t bad = 0;
    for (int i = 0; i < s_q_count; i++) {
        const unsigned char *b = (const unsigned char *)s_q_blocks[i];
        for (size_t k = 0; k < s_q_sizes[i]; k++) {
            if (b[k] != MT_POISON) bad++;
        }
    }
    return bad;
}

/** @brief Vypne karanténu a bloky v ní uvolní. */
static void mt_quarantine_flush(void)
{
    s_quarantine = false;
    for (int i = 0; i < s_q_count; i++) free(s_q_blocks[i]);
    s_q_count = 0;
}

/* ================================================================
 * Napodobené emu vlákno (obsluha fronty dbgapi)
 * ================================================================ */

/** @brief 1 = ukončit napodobené emu vlákno (atomicky). */
static gint s_emu_stop = 0;
/** @brief Napodobené emu vlákno. */
static GThread *s_emu_thread = NULL;

/**
 * @brief Tělo napodobeného emu vlákna: vyzvedává příkazy fronty a vykonává je jako emulátor.
 * @param user_data Nepoužito.
 * @return NULL
 */
static gpointer mt_emu_thread(gpointer user_data)
{
    (void)user_data;
    while (!g_atomic_int_get(&s_emu_stop)) {
        st_DBGAPI_CMDRQ *rq = dbgapi_emu_dequeue(&g_dbgapi_cmdrq_queue);
        if (!rq) {
            (void)dbgapi_emu_wait_for_cmd(&g_dbgapi_cmdrq_queue, 5);
            continue;
        }
        dbgapi_emu_dispatch(rq);
        dbgapi_emu_complete(rq);
    }
    return NULL;
}

/**
 * @brief Bajt regionu Logical Z80 přímo z jádra.
 * @param addr Adresa.
 * @return Bajt.
 */
static uint8_t mt_peek(uint32_t addr)
{
    int n = 0;
    st_REGION_DESC *r = dbgapi_regions_enumerate_dup(&n);
    int id = -1;
    for (int i = 0; i < n; i++) {
        if (r[i].kind == REGION_KIND_LOGICAL && r[i].sub_id == 0) id = r[i].id;
    }
    g_free(r);
    uint8_t b = 0;
    TEST_ASSERT_EQUAL_INT(1, dbgapi_regions_read(id, addr, &b, 1));
    return b;
}

/** @brief Testovací kontext ImGui. */
static ImGuiContext *s_ctx = NULL;

void setUp(void)
{
    dbgapi_init(&g_dbgapi_cmdrq_queue);
    g_atomic_int_set(&s_emu_stop, 0);
    s_emu_thread = g_thread_new("fake-emu", mt_emu_thread, NULL);
    /* měřítko 1,0 a 100 % (testy S19 ho mění) */
    ui_scale_set_monitor(1.0f);
    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
    s_ctx = mt_context_create();
    s_stub_calls = 0;
    s_memmap_calls = 0;
    memset(&s_mh_calls, 0, sizeof(s_mh_calls));
}

void tearDown(void)
{
    /* okna zavřít, instance #2 až #5 se smažou */
    s_gui.showMemoryBrowserWindow = false;
    for (int i = 0; i < 4; i++) s_gui.showMemoryBrowserWindowExtra[i] = false;
    s_gui.showMemoryDiffWindow = false;
    s_gui.showMembrowserCharInserter = false;
    s_gui.showMemoryHeatmapWindow = false;
    mt_frames(2);
    mt_quarantine_flush();
    mt_context_destroy(s_ctx);
    s_ctx = NULL;
    s_mb_main_pos = ImVec2(10.0f, 10.0f); /* poloha z mt_viewports_enable() */
    s_mb_main_pos_free = false;
    g_atomic_int_set(&s_emu_stop, 1);
    g_thread_join(s_emu_thread);
    s_emu_thread = NULL;
    dbgapi_destroy(&g_dbgapi_cmdrq_queue);
}

/* ================================================================
 * Char Inserter
 * ================================================================ */

/**
 * @brief V186: Char Inserter navázaný na hledání instance #2 po jejím zavření nezapíše do uvolněné paměti.
 *
 * `[+]` v panelu hledání instance #2 otevře Char Inserter v režimu
 * zpětného volání. Instance #2 se zavřením okna smaže; klik do mřížky pak
 * dřív zapsal bajt do vzoru hledání smazané instance. Smazaná instance je
 * v karanténě s hlídacím vzorem; po kliku musí vzor zůstat celý a okno
 * musí říct, že cíl zanikl.
 */
static void test_char_inserter_target_closed(void)
{
    /* výchozí stav instance #2 (typ hledání Bytes s tlačítkem [+]); bez INI by zůstal typ 0 */
    const st_MEMBROWSER_STATE def = membrowser_state_default(1);
    membrowser_state_save_to_persisted(&def);
    s_gui.showMemoryBrowserWindowExtra[0] = true;
    mt_frames(3);
    mt_click_mark("mb.search_btn");
    mt_frames(2);
    mt_click_mark("mb.search_insert_char");
    mt_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showMembrowserCharInserter, "[+] must open the Char Inserter");

    /* zavřít #2: instance se smaže (operator delete), blok zůstane v karanténě */
    s_quarantine = true;
    s_gui.showMemoryBrowserWindowExtra[0] = false;
    mt_frame();
    s_quarantine = false;
    TEST_ASSERT_TRUE_MESSAGE(s_q_count > 0, "closing Memory Browser #2 must delete its instance");

    mt_frames(2);
    mt_click_mark("ci.cell_41");
    mt_frames(2);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, (unsigned)mt_quarantine_damage(), "click in the grid wrote into the deleted Memory Browser #2");
    const ImVec4 r = ui_test_rect("ci.target_closed");
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, "the Char Inserter must say that its target was closed");

    /* nová instance #2 se nenaváže sama: Char Inserter zůstane odpojený */
    s_gui.showMemoryBrowserWindowExtra[0] = true;
    mt_frames(3);
    TEST_ASSERT_FALSE_MESSAGE(membrowser_char_inserter_is_attached(), "a new instance #2 must not take over the old target");

    /* režim kurzoru (Insert character... z nabídky instance #2): zavření také odpojí */
    membrowser_char_inserter_open(1);
    mt_frames(2);
    TEST_ASSERT_TRUE(membrowser_char_inserter_is_attached());
    s_gui.showMemoryBrowserWindowExtra[0] = false;
    mt_frames(2);
    TEST_ASSERT_FALSE_MESSAGE(membrowser_char_inserter_is_attached(), "closing the cursor target must detach the Char Inserter");
}

/* ================================================================
 * Memory Browser
 * ================================================================ */

/**
 * @brief Najde vnitřní okno tabulky hex pohledu instance (rolovací část tabulky).
 * @param win_id ID okna instance ("mb_main", "mb_2", ...).
 * @return Okno tabulky, nebo NULL.
 */
static ImGuiWindow *mt_hex_table_window(const char *win_id)
{
    char suffix[32];
    snprintf(suffix, sizeof(suffix), "###%s", win_id);
    ImGuiContext &g = *GImGui;
    for (ImGuiWindow *w : g.Windows) {
        if (!w->RootWindow || !strstr(w->Name, "mb_hex_table")) continue;
        const char *root = w->RootWindow->Name;
        const size_t rl = strlen(root), sl = strlen(suffix);
        if (rl >= sl && strcmp(root + rl - sl, suffix) == 0) return w;
    }
    return NULL;
}

/**
 * @brief Uloží výchozí stav instance s daným kurzorem (instance si ho vezme při vytvoření).
 * @param idx    Index instance (0 = hlavní).
 * @param cursor Adresa kurzoru v regionu Logical Z80.
 */
static void mt_persist_instance(int idx, uint32_t cursor)
{
    st_MEMBROWSER_STATE st = membrowser_state_default(idx);
    st.cursor_addr = cursor;
    membrowser_state_save_to_persisted(&st);
}

/**
 * @brief V171: odrolovaný hex pohled jedné instance zůstane, když druhá instance má kurzor na jiném řádku.
 *
 * Poslední řádek kurzoru pro automatický posun byl jedna statická proměnná
 * pro všechny instance: se dvěma otevřenými okny s kurzorem na různých
 * řádcích se "kurzor se pohnul" splnilo každý snímek a pohled odrolovaný
 * od kurzoru skočil zpět na kurzor.
 */
static void test_scroll_kept_with_two_instances(void)
{
    mt_persist_instance(0, 0x0000);
    mt_persist_instance(1, 0x0040);
    s_gui.showMemoryBrowserWindow = true;
    s_gui.showMemoryBrowserWindowExtra[0] = true;
    mt_frames(4);

    ImGuiWindow *tw = mt_hex_table_window("mb_2");
    TEST_ASSERT_NOT_NULL_MESSAGE(tw, "hex table of Memory Browser #2 not found");
    const float row_h = ImGui::GetFontSize() + GImGui->Style.ItemSpacing.y;
    ImGui::SetScrollY(tw, row_h * 1000.0f);
    mt_frames(4);
    TEST_ASSERT_TRUE_MESSAGE(tw->Scroll.y > row_h * 900.0f, "Memory Browser #2 jumped back to its cursor although the cursor did not move");

    /* skutečný pohyb kurzoru pohled na kurzor dál vrátí: Home v okně #2 */
    ImGui::SetWindowFocus(NULL);
    ImGui::FocusWindow(tw->RootWindow);
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiKey_End, true);
    mt_frame();
    io.AddKeyEvent(ImGuiKey_End, false);
    mt_frames(3);
    io.AddKeyEvent(ImGuiKey_Home, true);
    mt_frame();
    io.AddKeyEvent(ImGuiKey_Home, false);
    mt_frames(3);
    TEST_ASSERT_TRUE_MESSAGE(tw->Scroll.y < row_h * 2.0f, "a cursor move must still scroll the view to the cursor");
}

/**
 * @brief Stiskne a pustí klávesu (dva snímky), volitelně s Ctrl.
 * @param key  Klávesa.
 * @param ctrl true = s Ctrl.
 */
static void mt_key(ImGuiKey key, bool ctrl)
{
    ImGuiIO &io = ImGui::GetIO();
    if (ctrl) io.AddKeyEvent(ImGuiMod_Ctrl, true);
    io.AddKeyEvent(key, true);
    mt_frame();
    io.AddKeyEvent(key, false);
    if (ctrl) io.AddKeyEvent(ImGuiMod_Ctrl, false);
    mt_frame();
}

/**
 * @brief Kurzor instance Memory Browseru.
 * @param idx Index instance.
 * @return Adresa kurzoru (test selže, když instance nemá region).
 */
static uint32_t mt_cursor(int idx)
{
    uint32_t cur = 0xFFFFFFFFu;
    bool w = false;
    int enc = 0;
    TEST_ASSERT_TRUE(membrowser_window_get_cursor_info(idx, &cur, &w, &enc, NULL, 0));
    return cur;
}

/** @brief Text aktivního textového pole, nebo NULL, když žádné pole nemá fokus. */
static const char *mt_active_text(void)
{
    ImGuiInputTextState *s = ImGui::GetInputTextState(ImGui::GetActiveID());
    return s ? s->TextA.Data : NULL;
}

/**
 * @brief V173: šipky, Home a End při psaní do pole adresy kurzor v hex pohledu neposunou; Ctrl+F dá fokus do pole hledání.
 */
static void test_nav_keys_ignored_in_text_field(void)
{
    /* hlavní instance žije od prvního testu dál; kurzor nastaví skok z jiného okna */
    membrowser_window_show_at(REGION_KIND_LOGICAL, 0, 0x0100);
    mt_frames(3);
    TEST_ASSERT_EQUAL_HEX32(0x0100, mt_cursor(0));

    /* každá klávesa s fokusem v poli (šipky nahoru a dolů pole opustí navigací ImGui, proto znovu klik) */
    const ImGuiKey keys[] = { ImGuiKey_DownArrow, ImGuiKey_UpArrow, ImGuiKey_RightArrow, ImGuiKey_LeftArrow,
                              ImGuiKey_Home, ImGuiKey_End, ImGuiKey_PageDown, ImGuiKey_PageUp };
    ImVec4 goto_hex, goto_dec;
    ui_widgets_test_hexdec_rects(&goto_hex, &goto_dec);
    for (ImGuiKey k : keys) {
        mt_click_at((goto_hex.x + goto_hex.z) * 0.5f, (goto_hex.y + goto_hex.w) * 0.5f);
        TEST_ASSERT_NOT_NULL_MESSAGE(mt_active_text(), "click must activate the hex field of Go to");
        mt_key(k, false);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(0x0100, mt_cursor(0), ImGui::GetKeyName(k));
    }
    mt_click_at((goto_hex.x + goto_hex.z) * 0.5f, (goto_hex.y + goto_hex.w) * 0.5f);

    /* mimo pole šipka kurzor posune (Esc ukončí úpravu pole) */
    mt_key(ImGuiKey_Escape, false);
    TEST_ASSERT_NULL(mt_active_text());
    mt_key(ImGuiKey_RightArrow, false);
    TEST_ASSERT_EQUAL_HEX32(0x0101, mt_cursor(0));

    /* Ctrl+F otevře panel hledání a dá fokus do pole vzoru */
    mt_key(ImGuiKey_F, true);
    mt_frames(2);
    TEST_ASSERT_NOT_NULL_MESSAGE(mt_active_text(), "Ctrl+F must put the keyboard focus into the search field");
    ImGui::GetIO().AddInputCharactersUTF8("41");
    mt_frames(2);
    TEST_ASSERT_EQUAL_STRING("41", mt_active_text());
    mt_key(ImGuiKey_LeftArrow, false);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0x0101, mt_cursor(0), "arrow key in the search field moved the cursor");
}

/**
 * @brief Navigační klávesy hex pohledu patří jen jemu: kurzor navigace ImGui nepřejde na prvek lišty a Enter ho nestiskne.
 *
 * Prvek lišty, na který se naposledy kliklo, zůstává vybraný pro navigaci ImGui. Šipka, kterou si okno
 * nepřivlastní, posune kurzor hex pohledu a zároveň tuto navigaci.
 */
static void test_nav_keys_do_not_move_imgui_nav(void)
{
    membrowser_window_show_at(REGION_KIND_LOGICAL, 0, 0x8000);
    mt_frames(3);
    st_MEMBROWSER_STATE *st = membrowser_window_test_state(0);
    mt_click_mark("mb.page_next");
    mt_frames(2);
    const uint32_t start = mt_cursor(0);
    ImGuiID nav = GImGui->NavId;

    const ImGuiKey keys[] = { ImGuiKey_RightArrow, ImGuiKey_DownArrow, ImGuiKey_LeftArrow, ImGuiKey_UpArrow,
                              ImGuiKey_PageDown, ImGuiKey_PageUp };
    uint32_t last = start;
    for (ImGuiKey k : keys) {
        mt_key(k, false);
        mt_frames(2);
        TEST_ASSERT_TRUE_MESSAGE(mt_cursor(0) != last, ImGui::GetKeyName(k));
        last = mt_cursor(0);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(nav, GImGui->NavId, ImGui::GetKeyName(k));
        TEST_ASSERT_FALSE_MESSAGE(GImGui->NavCursorVisible, ImGui::GetKeyName(k));
    }
    TEST_ASSERT_EQUAL_HEX32(start, last);

    /* v nabídkové liště (po stisku samotného Alt) patří šipky jí, ne hex pohledu */
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiMod_Alt, true);
    io.AddKeyEvent(ImGuiKey_LeftAlt, true);
    mt_frames(2);
    io.AddKeyEvent(ImGuiMod_Alt, false);
    io.AddKeyEvent(ImGuiKey_LeftAlt, false);
    mt_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(ImGuiNavLayer_Menu, GImGui->NavLayer, "Alt moves the navigation to the menu bar");
    const ImGuiID menu = GImGui->NavId;
    mt_key(ImGuiKey_RightArrow, false);
    mt_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(menu != GImGui->NavId, "the arrow moves along the menu bar");
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(start, mt_cursor(0), "the hex cursor stays");
    mt_key(ImGuiKey_Escape, false);
    mt_frames(2);
    TEST_ASSERT_EQUAL_INT(ImGuiNavLayer_Main, GImGui->NavLayer);
    ImGui::SetNavCursorVisible(false);
    nav = GImGui->NavId;

    /* v editaci přepíná Tab sloupec a navigaci ImGui také nehýbe */
    st->edit_enabled = true;
    st->edit_mode = MEMBROWSER_EDIT_HEX;
    mt_frames(2);
    mt_key(ImGuiKey_Tab, false);
    mt_frames(2);
    TEST_ASSERT_EQUAL_INT(MEMBROWSER_EDIT_ASCII, st->edit_mode);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(nav, GImGui->NavId, "Tab in Edit must not move the ImGui navigation");
    TEST_ASSERT_FALSE(GImGui->NavCursorVisible);
    st->edit_mode = MEMBROWSER_EDIT_HEX;
    st->edit_enabled = false;
    mt_frames(1);
}

/**
 * @brief Stiskne kombinaci modifikátorů se znakem ve frontě (dva snímky).
 * @param ctrl   true = Ctrl.
 * @param alt    true = Alt.
 * @param ralt   true = navíc klávesa pravý Alt.
 * @param c      Znak, který systém pošle jako text.
 */
static void mt_char_with_mods(bool ctrl, bool alt, bool ralt, unsigned c)
{
    ImGuiIO &io = ImGui::GetIO();
    if (ctrl) io.AddKeyEvent(ImGuiMod_Ctrl, true);
    if (alt) io.AddKeyEvent(ImGuiMod_Alt, true);
    if (ralt) io.AddKeyEvent(ImGuiKey_RightAlt, true);
    mt_frame();
    io.AddInputCharacter(c);
    mt_frame();
    if (ctrl) io.AddKeyEvent(ImGuiMod_Ctrl, false);
    if (alt) io.AddKeyEvent(ImGuiMod_Alt, false);
    if (ralt) io.AddKeyEvent(ImGuiKey_RightAlt, false);
    mt_frames(2);
}

static void mt_main_ready(uint32_t addr, bool edit);

/**
 * @brief Editace ASCII zapíše znak psaný přes AltGr (ve Windows Ctrl + Alt, jinde pravý Alt); samotné Ctrl a Alt ne.
 */
static void test_ascii_edit_altgr(void)
{
    mt_main_ready(0x8000, true);
    st_MEMBROWSER_STATE *st = membrowser_window_test_state(0);
    st->edit_mode = MEMBROWSER_EDIT_ASCII;
    mt_frames(2);

    const struct { bool ctrl, alt, ralt; unsigned c; bool writes; } cases[] = {
        { true, true, false, '@', true },   { true, true, true, '{', true },  { false, true, true, '#', true },
        { true, false, false, 'f', false }, { false, true, false, 'e', false },
    };
    for (const auto &t : cases) {
        char msg[64];
        snprintf(msg, sizeof(msg), "ctrl %d alt %d right alt %d char %c", t.ctrl, t.alt, t.ralt, (int)t.c);
        const uint32_t at = mt_cursor(0);
        const uint8_t before = mt_peek(at);
        mt_char_with_mods(t.ctrl, t.alt, t.ralt, t.c);
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(t.writes ? (uint8_t)t.c : before, mt_peek(at), msg);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(t.writes ? at + 1 : at, mt_cursor(0), msg);
    }

    /* ve sloupci hex znak přes AltGr nic nezapíše */
    st->edit_mode = MEMBROWSER_EDIT_HEX;
    mt_frames(1);
    const uint32_t at = mt_cursor(0);
    const uint8_t before = mt_peek(at);
    mt_char_with_mods(true, true, false, 'a');
    TEST_ASSERT_EQUAL_HEX8(before, mt_peek(at));
    st->edit_enabled = false;
    mt_frames(1);
}

/**
 * @brief Klikne pravým tlačítkem do bodu (čtyři snímky); myš zůstane na místě.
 * @param x Vodorovně v px obrazovky.
 * @param y Svisle v px obrazovky.
 */
static void mt_right_click_at(float x, float y)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(x, y);
    mt_frame();
    io.AddMouseButtonEvent(1, true);
    mt_frame();
    io.AddMouseButtonEvent(1, false);
    mt_frame();
    mt_frame();
}

/** @brief Je v instanci zapnutý Edit (a region zapisovatelný)? */
static bool mt_edit_on(int idx)
{
    uint32_t cur = 0;
    bool w = false;
    int enc = 0;
    TEST_ASSERT_TRUE(membrowser_window_get_cursor_info(idx, &cur, &w, &enc, NULL, 0));
    return w;
}

/**
 * @brief Připraví hlavní instanci: kurzor na adrese, okno s fokusem (klik na bajt kurzoru), Edit podle přání.
 * @param addr Adresa kurzoru v Logical Z80.
 * @param edit true = zapnout Edit (F2).
 */
static void mt_main_ready(uint32_t addr, bool edit)
{
    /* okno nejdřív nakreslit (nový kontext ImGui), pak skok: automatický posun
     * na kurzor potřebuje známou výšku tabulky a změnu řádku kurzoru (instance
     * žije přes testy, kontext ImGui ne) */
    s_gui.showMemoryBrowserWindow = true;
    membrowser_window_show_at(REGION_KIND_LOGICAL, 0, addr ^ 0x8000u);
    mt_frames(3);
    membrowser_window_show_at(REGION_KIND_LOGICAL, 0, addr);
    mt_frames(4);
    mt_click_mark("mb.hex_cursor");
    TEST_ASSERT_EQUAL_HEX32(addr, mt_cursor(0));
    if (mt_edit_on(0) != edit) mt_key(ImGuiKey_F2, false);
    TEST_ASSERT_EQUAL(edit, mt_edit_on(0));
}

/**
 * @brief V172 (hypotéza): klik do položky kontextové nabídky, která leží nad řádky hex pohledu, kurzor neposune.
 */
static void test_click_in_menu_keeps_cursor(void)
{
    mt_main_ready(0x0200, false);
    const ImVec4 r = ui_test_rect("mb.hex_cursor");
    mt_right_click_at((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
    ImGuiContext &g = *GImGui;
    TEST_ASSERT_TRUE_MESSAGE(g.OpenPopupStack.Size > 0, "right click must open the row menu");
    ImGuiWindow *menu = g.OpenPopupStack.back().Window;
    TEST_ASSERT_NOT_NULL(menu);

    /* druhá položka (Show in Memory Map) leží o řádek či dva níž nad bajty hex pohledu */
    const float item_h = ImGui::GetFontSize() + g.Style.ItemSpacing.y;
    mt_click_at(menu->Pos.x + g.Style.WindowPadding.x + 10.0f, menu->Pos.y + g.Style.WindowPadding.y + item_h * 1.5f);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_memmap_calls, "the click must hit Show in Memory Map");
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0x0200, mt_cursor(0), "click into the menu moved the hex view cursor");

    /* pravý klik na jiný bajt (dva řádky výš) při otevřené nabídce: kurzor se přesune, nabídka se otevře znovu */
    mt_right_click_at((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
    TEST_ASSERT_TRUE(g.OpenPopupStack.Size > 0);
    const float row_h = ImGui::GetFontSize() + g.Style.ItemSpacing.y;
    mt_right_click_at((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f - row_h * 2.0f);
    TEST_ASSERT_TRUE_MESSAGE(mt_cursor(0) < 0x0200, "right click on another byte with the menu open must move the cursor");
    TEST_ASSERT_TRUE_MESSAGE(g.OpenPopupStack.Size > 0, "right click on another byte must open the row menu again");
    mt_key(ImGuiKey_Escape, false);
    mt_frames(2);

    /* rozbalená nabídka View > Encoding (dřív kombo Encoding): její spodní položky leží nad řádky hex pohledu */
    const uint32_t cur_before = mt_cursor(0);
    mt_click_mark("mb.menu_view");
    mt_hover_mark("mb.view_enc");
    mt_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(g.OpenPopupStack.Size > 1, "View > Encoding must be open");
    ImGuiWindow *list = g.OpenPopupStack.back().Window;
    const ImVec4 hex = ui_test_rect("mb.hex_cursor");
    const float item_y = list->Pos.y + list->Size.y - g.Style.WindowPadding.y - item_h * 0.5f;
    TEST_ASSERT_TRUE_MESSAGE(item_y > hex.y - row_h * 20.0f, "menu item must lie over the hex rows");
    mt_click_at(list->Pos.x + g.Style.WindowPadding.x + 10.0f, item_y);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(cur_before, mt_cursor(0), "click into View > Encoding moved the hex view cursor");
}

/**
 * @brief V174 (hypotéza): Esc a hex klávesy při otevřeném modálu Fill nebo rozbaleném kombu nepatří hex pohledu.
 */
static void test_keys_under_modal_and_combo(void)
{
    /* úprava bajtu 0x02F0 (dvě hex číslice) dá do zásobníku undo záznam pro Ctrl+Z */
    mt_main_ready(0x02F0, true);
    const uint8_t orig_2f0 = mt_peek(0x02F0);
    const uint8_t new_2f0 = (uint8_t)(orig_2f0 ^ 0x11);
    mt_key((ImGuiKey)(((new_2f0 >> 4) < 10) ? ImGuiKey_0 + (new_2f0 >> 4) : ImGuiKey_A + (new_2f0 >> 4) - 10), false);
    mt_key((ImGuiKey)(((new_2f0 & 15) < 10) ? ImGuiKey_0 + (new_2f0 & 15) : ImGuiKey_A + (new_2f0 & 15) - 10), false);
    TEST_ASSERT_EQUAL_HEX8(new_2f0, mt_peek(0x02F0));
    membrowser_window_show_at(REGION_KIND_LOGICAL, 0, 0x0300);
    mt_frames(3);
    TEST_ASSERT_EQUAL_HEX32(0x0300, mt_cursor(0));
    const uint8_t before = mt_peek(0x0300);

    /* modál Fill (jako Fill at cursor... z nabídky řádku) */
    membrowser_fill_dialog_request_open(0, REGION_KIND_LOGICAL, 0, 0x0300, 0x10000, "Logical Z80");
    mt_frames(3);
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "Fill dialog must be open");
    const ImGuiKey hex_key = (before & 0xF0) == 0xA0 ? ImGuiKey_5 : ImGuiKey_A;
    mt_key(hex_key, false);
    mt_frames(2);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(before, mt_peek(0x0300), "hex key under the Fill dialog wrote into memory");
    TEST_ASSERT_NULL_MESSAGE(membrowser_hexview_get_edit_error(0), "hex key under the Fill dialog tried to write");
    mt_key(ImGuiKey_DownArrow, false);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0x0300, mt_cursor(0), "arrow key under the Fill dialog moved the cursor");
    mt_key(ImGuiKey_Z, true);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(new_2f0, mt_peek(0x02F0), "Ctrl+Z under the Fill dialog undid an edit");
    /* Esc zavře modál (11c) a do okna pod ním nedojde: Edit zůstane */
    mt_key(ImGuiKey_Escape, false);
    TEST_ASSERT_TRUE_MESSAGE(mt_edit_on(0), "Esc under the Fill dialog turned Edit off");
    TEST_ASSERT_FALSE_MESSAGE(mt_popup_named("mb_fill_dialog"), "Esc closes the Fill dialog");
    mt_frames(2);

    /* rozbalená nabídka okna (dřív kombo Encoding): Esc ji zavře a Edit nechá */
    mt_click_mark("mb.menu_view");
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "View menu must be open");
    mt_key(ImGuiKey_Escape, false);
    TEST_ASSERT_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
    TEST_ASSERT_TRUE_MESSAGE(mt_edit_on(0), "Esc that closed the menu also turned Edit off");
}

/**
 * @brief Nový nález: klik na poslední bajt řádku vybere ten bajt, ne bajt o dva vlevo.
 *
 * Hit-test bral šířku znaku z ImGui::CalcTextSize("0"), která se
 * zaokrouhluje nahoru na celé px; neproporcionální písmo má ale posun
 * znaku necelý (16 px písmo: 7,33 px), takže se chyba sčítala přes řádek
 * a klik do pravé části řádku vybral jiný bajt.
 */
static void test_click_last_byte_of_row(void)
{
    s_gui.showMemoryBrowserWindow = true;
    mt_frames(3);
    membrowser_window_show_at(REGION_KIND_LOGICAL, 0, 0x02FF);
    mt_frames(4);
    const ImVec4 last = ui_test_rect("mb.hex_cursor");
    TEST_ASSERT_TRUE(last.z > last.x);
    membrowser_window_show_at(REGION_KIND_LOGICAL, 0, 0x02F0);
    mt_frames(4);
    /* první a druhá číslice posledního bajtu */
    mt_click_at(last.x + 2.0f, (last.y + last.w) * 0.5f);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0x02FF, mt_cursor(0), "click on the first digit of the last byte selected another byte");
    membrowser_window_show_at(REGION_KIND_LOGICAL, 0, 0x02F0);
    mt_frames(4);
    mt_click_at(last.x + (last.z - last.x) * 0.3f, (last.y + last.w) * 0.5f);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0x02FF, mt_cursor(0), "click on the second digit of the last byte selected another byte");
}

/** @brief Zastaví napodobené emu vlákno (zápisy pak po 1 s limitu selžou). */
static void mt_emu_stop(void)
{
    g_atomic_int_set(&s_emu_stop, 1);
    g_thread_join(s_emu_thread);
    s_emu_thread = NULL;
}

/** @brief Znovu spustí napodobené emu vlákno. */
static void mt_emu_start(void)
{
    g_atomic_int_set(&s_emu_stop, 0);
    s_emu_thread = g_thread_new("fake-emu", mt_emu_thread, NULL);
}

/**
 * @brief Stiskne hex číslici (0-F) jako klávesu.
 * @param nibble Hodnota 0 až 15.
 */
static void mt_hex_key(int nibble)
{
    mt_key((ImGuiKey)(nibble < 10 ? ImGuiKey_0 + nibble : ImGuiKey_A + nibble - 10), false);
}

/**
 * @brief Několik snímků s danou délkou snímku (posun času ImGui), pak zpět 1/60 s.
 * @param n       Počet snímků.
 * @param seconds Délka jednoho snímku v s.
 */
static void mt_frames_dt(int n, float seconds)
{
    ImGui::GetIO().DeltaTime = seconds;
    mt_frames(n);
    ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
}

/**
 * @brief V175: hláška výplně a undo a chyba editace po čase zmizí a novější hláška nahradí starší.
 */
static void test_status_messages_expire(void)
{
    mt_main_ready(0x02F0, true);
    const uint8_t orig = mt_peek(0x02F0);
    const uint8_t val = (uint8_t)(orig ^ 0x22);
    mt_hex_key(val >> 4);
    mt_hex_key(val & 15);
    TEST_ASSERT_EQUAL_HEX8(val, mt_peek(0x02F0));
    mt_key(ImGuiKey_Z, true);
    TEST_ASSERT_NOT_NULL_MESSAGE(membrowser_fill_dialog_last_status(0), "Ctrl+Z must report its result");
    mt_frames_dt(3, 1.0f);
    TEST_ASSERT_NOT_NULL_MESSAGE(membrowser_fill_dialog_last_status(0), "the undo message must stay for a few seconds");
    mt_frames_dt(4, 1.0f);
    TEST_ASSERT_NULL_MESSAGE(membrowser_fill_dialog_last_status(0), "the undo message must disappear after a few seconds");

    /* novější chyba zápisu nahradí hlášku undo (dřív měla hláška undo přednost napořád) */
    mt_key(ImGuiKey_Z, true);
    TEST_ASSERT_NOT_NULL(membrowser_fill_dialog_last_status(0));
    mt_emu_stop();
    mt_hex_key(5);
    mt_emu_start();
    TEST_ASSERT_NOT_NULL_MESSAGE(membrowser_hexview_get_edit_error(0), "failed write must report an edit error");
    TEST_ASSERT_NULL_MESSAGE(membrowser_fill_dialog_last_status(0), "a newer edit error must replace the undo message");
    mt_frames_dt(7, 1.0f);
    TEST_ASSERT_NULL_MESSAGE(membrowser_hexview_get_edit_error(0), "the edit error must disappear after a few seconds");

    /* novější hláška undo nahradí chybu zápisu */
    mt_emu_stop();
    mt_hex_key(5);
    mt_emu_start();
    TEST_ASSERT_NOT_NULL(membrowser_hexview_get_edit_error(0));
    mt_key(ImGuiKey_Y, true);
    TEST_ASSERT_NOT_NULL(membrowser_fill_dialog_last_status(0));
    TEST_ASSERT_NULL_MESSAGE(membrowser_hexview_get_edit_error(0), "a newer undo message must replace the edit error");
}

/* ================================================================
 * Memory Heatmap
 * ================================================================ */

/** @brief Jméno dočasného INI testů heatmapy (relativně k pracovnímu adresáři testu). */
#define MT_HEATMAP_INI "test_d11_heatmap.ini"

/**
 * @brief Uloží volby heatmapy do INI a načte je zpět, jako při ukončení a novém startu programu.
 *
 * @post g_mhmap_window má hodnoty přečtené z INI (zbytek výchozí).
 */
static void mt_heatmap_ini_roundtrip(void)
{
    {
        st_CFGROOT *r = cfgroot_new(MT_HEATMAP_INI);
        st_CFGMODULE *m = cfgroot_register_new_module(r, (char *)"DEBUGGER_MHMAP");
        /* registrace propaguje výchozí hodnoty: zálohovat a vrátit nastavené */
        const st_MHMAP_WINDOW keep = g_mhmap_window;
        mhmap_window_register_persistence(m);
        const int sel = keep.selected_region_idx;
        const unsigned zoom = keep.zoom;
        g_mhmap_window.selected_region_idx = sel;
        g_mhmap_window.zoom = zoom;
        FILE *fp = baseui_tools_file_open(MT_HEATMAP_INI, "w");
        TEST_ASSERT_NOT_NULL(fp);
        r->ini_fp = fp;
        cfgmodule_save(m);
        fclose(fp);
        r->ini_fp = NULL;
        cfgroot_destroy(r);
    }
    /* nový start: výchozí stav, pak načtení INI */
    g_mhmap_window.initialized = false;
    g_mhmap_window.selected_region_idx = -1;
    g_mhmap_window.zoom = 0;
    {
        st_CFGROOT *r = cfgroot_new(MT_HEATMAP_INI);
        st_CFGMODULE *m = cfgroot_register_new_module(r, (char *)"DEBUGGER_MHMAP");
        mhmap_window_register_persistence(m);
        cfgmodule_parse(m);
        cfgmodule_propagate(m);
        cfgroot_destroy(r);
    }
    char *lp = baseui_tools_file_name_locale_from_utf8(MT_HEATMAP_INI);
    if (lp) {
        remove(lp);
        baseui_tools_mem_free(lp);
    }
}

/**
 * @brief V193: uložený region heatmapy (mhwindow_selected_region_idx) se po startu použije.
 *
 * Dřív lišta záložek po startu vybrala první záložku a uloženou hodnotu
 * přepsala. Od 11b vybírá region seznam vlevo.
 */
static void test_heatmap_restores_region(void)
{
    mhmap_window_state_init();
    g_mhmap_window.selected_region_idx = 3; /* rom-upper (MZ-800), ve výchozí masce viditelný */
    g_mhmap_window.zoom = 2;
    mt_heatmap_ini_roundtrip();
    TEST_ASSERT_EQUAL_INT_MESSAGE(3, g_mhmap_window.selected_region_idx, "INI must keep the selected region");

    s_gui.showMemoryHeatmapWindow = true;
    mt_frames(5);
    TEST_ASSERT_EQUAL_INT_MESSAGE(3, g_mhmap_window.selected_region_idx, "the saved region must be selected after start");

    /* klik na první řádek seznamu regionů (Bus) volbu dál mění */
    mt_click_mark("hm.row0");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, g_mhmap_window.selected_region_idx, "a click on the Bus row must select region 0");
}

/**
 * @brief V194: zoom heatmapy 16 a 32 (nabízí je kombo i Ctrl + kolečko) se uloží a po startu obnoví.
 *
 * Dřív se mhwindow_zoom registroval s rozsahem 1 až 8, takže uložená 16 nebo
 * 32 se po startu nenačetla.
 */
static void test_heatmap_zoom_saved(void)
{
    mhmap_window_state_init();
    const unsigned zooms[] = { 1, 2, 4, 8, 16, 32 };
    for (unsigned z : zooms) {
        g_mhmap_window.zoom = z;
        g_mhmap_window.selected_region_idx = 0;
        mt_heatmap_ini_roundtrip();
        char msg[48];
        snprintf(msg, sizeof(msg), "zoom %u must survive the INI", z);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(z, g_mhmap_window.zoom, msg);
    }

    /* ručně upravené INI s hodnotou mimo kroky kombo (1, 2, 4, 8, 16, 32): okno ji srovná na nižší krok */
    g_mhmap_window.zoom = 5;
    s_gui.showMemoryHeatmapWindow = true;
    mt_frames(2);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(4, g_mhmap_window.zoom, "zoom 5 must snap to the step 4");
}

/* ================================================================
 * Memory Heatmap: kresba mřížky
 * ================================================================ */

/**
 * @brief Index regionu heatmapy podle technického jména.
 * @param name Technické jméno (st_MHMAP_EXPORT_REGION::name), např. "memext".
 * @return Index v tabulce mhmap_get_export_regions(); -1 = region neexistuje.
 */
static int mt_hm_region(const char *name)
{
    size_t count = 0;
    const st_MHMAP_EXPORT_REGION *regions = mhmap_get_export_regions(&count);
    for (size_t i = 0; i < count; i++) {
        if (strcmp(regions[i].name, name) == 0) return (int)i;
    }
    return -1;
}

/**
 * @brief Buňky živého regionu heatmapy (g_mhmap).
 * @param idx Index regionu (platný).
 * @return Pole buněk regionu.
 */
static st_MHMAP_CELL *mt_hm_cells(int idx)
{
    size_t count = 0;
    const st_MHMAP_EXPORT_REGION *regions = mhmap_get_export_regions(&count);
    TEST_ASSERT_TRUE(idx >= 0 && (size_t)idx < count);
    return (st_MHMAP_CELL *)regions[idx].buffer;
}

/**
 * @brief Naplní všechny buňky živého regionu nenulovými čítači, nebo je vynuluje.
 *
 * Každá buňka má R podle indexu (1 až 251), každá třetí navíc X; mřížka
 * pak kreslí všechny buňky (nejhorší případ kresby).
 *
 * @param idx Index regionu.
 * @param on  true = naplnit, false = vynulovat.
 */
static void mt_hm_fill(int idx, bool on)
{
    size_t count = 0;
    const st_MHMAP_EXPORT_REGION *regions = mhmap_get_export_regions(&count);
    TEST_ASSERT_TRUE(idx >= 0 && (size_t)idx < count);
    st_MHMAP_CELL *cells = (st_MHMAP_CELL *)regions[idx].buffer;
    if (!on) {
        memset(cells, 0, regions[idx].size_bytes);
        return;
    }
    for (unsigned i = 0; i < regions[idx].size_cells; i++) {
        cells[i].r = 1u + (i % 251u);
        cells[i].w = 0;
        cells[i].x = (i % 3u == 0) ? 7u : 0u;
        cells[i].s = 0;
    }
}

/** @brief Výsledek jednoho snímku mt_hm_grid_frame(). */
struct st_MT_HM_GRID
{
    int vtx;        /**< počet vrcholů, které přidala mhmap_grid_render() */
    double ms;      /**< doba volání mhmap_grid_render() v ms */
    ImRect clip;    /**< ořez vnořeného okna mřížky (viditelná část) */
    ImVec2 vmin;    /**< nejmenší souřadnice vrcholů buněk (bez pozadí a rámečku výběru) */
    ImVec2 vmax;    /**< největší souřadnice vrcholů buněk */
};

/**
 * @brief Jeden snímek: samotná mřížka regionu ve vnořeném okně pevné velikosti.
 *
 * Okno testu leží v rohu obrazovky, mřížka se kreslí do rolovacího
 * vnořeného okna přes celé okno jako v Memory Heatmap. Vrcholy buněk se
 * počítají bez prvních čtyř (černé pozadí); rámeček výběru se nekreslí
 * (výběr je zrušený).
 *
 * @param idx      Index regionu.
 * @param w        Šířka okna v px.
 * @param h        Výška okna v px.
 * @param scroll_y Svislý posun vnořeného okna nastavený v tomto snímku (platí od dalšího); záporný = beze změny.
 * @return Počet vrcholů, čas a ořez.
 */
static st_MT_HM_GRID mt_hm_grid_frame(int idx, float w, float h, float scroll_y)
{
    size_t count = 0;
    const st_MHMAP_EXPORT_REGION *regions = mhmap_get_export_regions(&count);
    const st_MHMAP_EXPORT_REGION *r = &regions[idx];
    st_MT_HM_GRID out = {};
    g_mhmap_window.selected_cell_offset = -1;
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(w, h));
    ImGui::Begin("##mt_hm_grid", NULL, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
    ImGui::BeginChild("##mt_hm_scroll", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
    if (scroll_y >= 0.0f) ImGui::SetScrollY(scroll_y);
    const st_MHMAP_CELL *cells = (const st_MHMAP_CELL *)r->buffer;
    const st_MHMAP_REGION_STATS st = mhmap_grid_compute_stats(cells, r->size_cells);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    out.clip = ImGui::GetCurrentWindow()->ClipRect;
    const int v0 = dl->VtxBuffer.Size;
    const gint64 t0 = g_get_monotonic_time();
    mhmap_grid_render(r, cells, &st);
    out.ms = (double)(g_get_monotonic_time() - t0) / 1000.0;
    out.vtx = dl->VtxBuffer.Size - v0;
    out.vmin = ImVec2(1e30f, 1e30f);
    out.vmax = ImVec2(-1e30f, -1e30f);
    for (int i = v0 + 4; i < dl->VtxBuffer.Size; i++) {
        const ImVec2 p = dl->VtxBuffer[i].pos;
        out.vmin = ImMin(out.vmin, p);
        out.vmax = ImMax(out.vmax, p);
    }
    ImGui::EndChild();
    ImGui::End();
    ImGui::EndFrame();
    return out;
}

/**
 * @brief 11b: mřížka kreslí jen buňky ve viditelné části vnořeného okna, i po odrolování.
 *
 * Dřív procházela a kreslila všechny buňky regionu (u Memextu 524 288
 * obdélníků za snímek), i když bylo vidět jen pár tisíc. Region Memext
 * (512 x 1024 buněk) má všechny buňky nenulové, okno 400 x 300 px, zoom 2.
 */
static void test_heatmap_grid_clipped(void)
{
    ImGui::GetIO().BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset; /* velké seznamy kreslení jako renderer aplikace */
    mhmap_window_state_init();
    const int idx = mt_hm_region("memext");
    TEST_ASSERT_TRUE(idx >= 0);
    mt_hm_fill(idx, true);
    g_mhmap_window.zoom = 2;
    g_mhmap_window.threshold = 0;
    const float w = 400.0f, h = 300.0f;
    /* nejvýš viditelné buňky (+1 částečná na každém okraji), 4 vrcholy na buňku */
    const int bound = (int)((w / 2.0f + 2.0f) * (h / 2.0f + 2.0f)) * 4;

    st_MT_HM_GRID g = mt_hm_grid_frame(idx, w, h, 0.0f);
    g = mt_hm_grid_frame(idx, w, h, -1.0f);
    char msg[128];
    snprintf(msg, sizeof(msg), "top: %d vertices, at most %d expected", g.vtx, bound);
    TEST_ASSERT_TRUE_MESSAGE(g.vtx > 0, "visible cells must be drawn");
    TEST_ASSERT_TRUE_MESSAGE(g.vtx <= bound, msg);
    TEST_ASSERT_TRUE_MESSAGE(g.vmin.y >= g.clip.Min.y - 2.0f && g.vmax.y <= g.clip.Max.y + 2.0f, "drawn cells must lie in the visible part");

    /* odrolováno doprostřed: kreslí se buňky, které jsou teď vidět */
    (void)mt_hm_grid_frame(idx, w, h, 1000.0f);
    g = mt_hm_grid_frame(idx, w, h, -1.0f);
    snprintf(msg, sizeof(msg), "scrolled: %d vertices, at most %d expected", g.vtx, bound);
    TEST_ASSERT_TRUE_MESSAGE(g.vtx > 0, "visible cells must be drawn after scrolling");
    TEST_ASSERT_TRUE_MESSAGE(g.vtx <= bound, msg);
    TEST_ASSERT_TRUE_MESSAGE(g.vmin.y >= g.clip.Min.y - 2.0f && g.vmax.y <= g.clip.Max.y + 2.0f,
                             "drawn cells must lie in the visible part after scrolling");
    TEST_ASSERT_TRUE_MESSAGE(g.vmin.y <= g.clip.Min.y + 2.0f && g.vmax.y >= g.clip.Max.y - 2.0f, "the visible part must be covered");
    mt_hm_fill(idx, false);
}

/**
 * @brief Celé číslo z proměnné prostředí.
 * @param name Jméno proměnné.
 * @param def  Hodnota, když proměnná chybí nebo je prázdná.
 * @return Hodnota.
 */
static int mt_env_int(const char *name, int def)
{
    const gchar *v = g_getenv(name);
    return (v && *v) ? atoi(v) : def;
}

/**
 * @brief Změří kresbu mřížky a snímek celého okna Memory Heatmap (jen s MZTEST_HM_PERF).
 *
 * Bez rendereru: měří se jen sestavení seznamu kreslení na procesoru
 * (rasterizace ne). Všechny buňky regionu jsou nenulové (nejhorší případ).
 * Scény mřížky: samotná mhmap_grid_render() ve vnořeném okně 800 x 600 px
 * pro Memext (512 x 1024 buněk) se zoomem 1, 2 a 8 a pro bus (256 x 256)
 * se zoomem 2. Scéna okna: celý snímek s oknem Memory Heatmap 1000 x 640
 * (vybraný region Memext, zoom 2) od NewFrame() po EndFrame(). Počet
 * snímků MZTEST_HM_PERF_FRAMES (výchozí 20).
 */
static void test_heatmap_perf_report(void)
{
    if (!g_getenv("MZTEST_HM_PERF")) {
        TEST_IGNORE_MESSAGE("set MZTEST_HM_PERF=1 to measure");
        return;
    }
    ImGui::GetIO().BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;
    const int frames = mt_env_int("MZTEST_HM_PERF_FRAMES", 20);
    mhmap_window_state_init();
    g_mhmap_window.threshold = 0;
    const int memext = mt_hm_region("memext");
    const int bus = mt_hm_region("bus");
    TEST_ASSERT_TRUE(memext >= 0 && bus >= 0);
    mt_hm_fill(memext, true);
    mt_hm_fill(bus, true);

    struct
    {
        const char *scene;
        int idx;
        unsigned zoom;
    } scenes[] = { { "grid-memext-z1", memext, 1 }, { "grid-memext-z2", memext, 2 }, { "grid-memext-z8", memext, 8 }, { "grid-bus-z2", bus, 2 } };
    for (const auto &s : scenes) {
        g_mhmap_window.zoom = s.zoom;
        (void)mt_hm_grid_frame(s.idx, 800.0f, 600.0f, 0.0f);
        double sum = 0.0, worst = 0.0;
        int vtx = 0;
        for (int f = 0; f < frames; f++) {
            const st_MT_HM_GRID g = mt_hm_grid_frame(s.idx, 800.0f, 600.0f, -1.0f);
            sum += g.ms;
            if (g.ms > worst) worst = g.ms;
            vtx = g.vtx;
        }
        printf("HM_PERF scene=%s frames=%d mean_ms=%.3f max_ms=%.3f vtx=%d\n", s.scene, frames, sum / (double)frames, worst, vtx);
    }

    /* celé okno: Memext vybraný jako uložený region (obnoví se při prvním kreslení) */
    g_mhmap_window.zoom = 2;
    g_mhmap_window.selected_region_idx = memext;
    s_gui.showMemoryHeatmapWindow = true;
    mt_frames(3);
    ImGui::SetWindowSize("###Memory Heatmap##mhmap_main##Memory Heatmap##mhmap_main", ImVec2(1000.0f, 640.0f));
    mt_frames(3);
    TEST_ASSERT_EQUAL_INT_MESSAGE(memext, g_mhmap_window.selected_region_idx, "the window must show Memext");
    double sum = 0.0, worst = 0.0;
    for (int f = 0; f < frames; f++) {
        const gint64 t0 = g_get_monotonic_time();
        mt_frame();
        const double ms = (double)(g_get_monotonic_time() - t0) / 1000.0;
        sum += ms;
        if (ms > worst) worst = ms;
    }
    printf("HM_PERF scene=window-memext-z2 frames=%d mean_ms=%.3f max_ms=%.3f\n", frames, sum / (double)frames, worst);
    fflush(stdout);
    s_gui.showMemoryHeatmapWindow = false;
    mt_frames(1);
    mt_hm_fill(memext, false);
    mt_hm_fill(bus, false);
}

/* ================================================================
 * Memory Heatmap: okno (11b)
 * ================================================================ */

/**
 * @brief Otevře okno Memory Heatmap s výchozími volbami a vybraným regionem.
 * @param region Index vybraného regionu.
 */
static void mt_hm_open(int region)
{
    mhmap_window_state_init();
    g_mhmap_window.selected_region_idx = region;
    g_mhmap_window.side_panel_visible = true;
    g_mhmap_window.show_s_category = true;
    g_mhmap_window.color_mode = MHMAP_WINDOW_COLOR_RGB;
    g_mhmap_window.zoom = 2;
    g_mhmap_window.threshold = 0;
    g_debugger.mhmap_mode = DEBUGGER_MHMAP_MODE_OFF;
    s_gui.showMemoryHeatmapWindow = true;
    mt_mouse_away();
    mt_frames(3);
}

/**
 * @brief Je obdélník značky ui_test_mark() neprázdný?
 * @param mark Jméno značky.
 * @return true = značka existuje a má plochu.
 */
static bool mt_mark_exists(const char *mark)
{
    const ImVec4 r = ui_test_rect(mark);
    return r.z > r.x && r.w > r.y;
}

/**
 * @brief 11b: okno v rámu nástroje: výchozí velikost, nabídková lišta, lišta, seznam regionů, boční panel, stavový řádek.
 *
 * Dřív 820 x 486 bez nabídky; lišta s přepínači a tlačítky, záložky
 * regionů s interními jmény, stav pod lištou se jménem režimu
 * "mhmap_mode=OFF" (V195).
 */
static void test_heatmap_window_layout(void)
{
    mt_hm_open(0);
    ImGuiWindow *w = ImGui::FindWindowByName(MT_HM_WIN);
    TEST_ASSERT_NOT_NULL(w);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, MHMAP_WIN_W, w->Size.x, "default width at scale 1.0");
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, MHMAP_WIN_H, w->Size.y, "default height at scale 1.0");
    TEST_ASSERT_TRUE_MESSAGE((w->Flags & ImGuiWindowFlags_MenuBar) != 0, "the window has a menu bar");
    TEST_ASSERT_FALSE_MESSAGE(w->ScrollbarY, "no window scrollbar at the default size");
    TEST_ASSERT_FALSE(w->ScrollbarX);
    const char *const marks[] = { "hm.menu_file", "hm.menu_view", "hm.mode", "hm.channel", "hm.scale", "hm.threshold", "hm.zoom",
                                  "hm.row0", "hm.side", "hm.reset_region" };
    for (const char *m : marks) TEST_ASSERT_TRUE_MESSAGE(mt_mark_exists(m), m);
    const char *left = ui_table_tool_test_statusline_left();
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(left, "Not recording"), left);
    TEST_ASSERT_NULL_MESSAGE(strstr(left, "mhmap_mode"), "no internal mode name in the window");
}

/**
 * @brief 11b: bez dat a bez záznamu ukáže okno místo černé mřížky prázdný stav s návodem; s daty mřížku.
 *
 * Dřív černá mřížka a jen zašedlý řádek stavu (V197).
 */
static void test_heatmap_empty_state(void)
{
    const int ram = mt_hm_region("ram");
    mt_hm_open(ram);
    TEST_ASSERT_FALSE_MESSAGE(mhmap_window_test_grid_shown(), "an empty region without recording shows the empty state");
    st_MHMAP_CELL *cells = mt_hm_cells(ram);
    cells[0x1234].x = 5;
    mt_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(mhmap_window_test_grid_shown(), "a region with counts shows the grid");
    cells[0x1234].x = 0;
}

/**
 * @brief 11b: kanál barvy jako řada štítků: jen jeden zapnutý, S zakázané bez Show S.
 */
static void test_heatmap_channel_chips(void)
{
    mt_hm_open(0);
    g_mhmap_window.show_s_category = false;
    mt_frames(2);
    ImVec4 r = ui_widgets_test_chip_rect(4);
    mt_click_at((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
    TEST_ASSERT_EQUAL_INT_MESSAGE(MHMAP_WINDOW_COLOR_RGB, g_mhmap_window.color_mode, "S is disabled while Show S is off");
    r = ui_widgets_test_chip_rect(1);
    mt_click_at((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
    TEST_ASSERT_EQUAL_INT_MESSAGE(MHMAP_WINDOW_COLOR_R, g_mhmap_window.color_mode, "R chip selects channel R");
    r = ui_widgets_test_chip_rect(1);
    mt_click_at((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
    TEST_ASSERT_EQUAL_INT_MESSAGE(MHMAP_WINDOW_COLOR_R, g_mhmap_window.color_mode, "a second click keeps one channel on");
    g_mhmap_window.show_s_category = true;
    mt_frames(2);
    r = ui_widgets_test_chip_rect(4);
    mt_click_at((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
    TEST_ASSERT_EQUAL_INT_MESSAGE(MHMAP_WINDOW_COLOR_S, g_mhmap_window.color_mode, "S works with Show S on");
}

/**
 * @brief 11b: Reset Region a Reset All se ptají; Esc v dotazu zruší a okno nechá otevřené, Enter vynuluje.
 *
 * Dřív nulovaly čítače bez dotazu (V198).
 */
static void test_heatmap_reset_asks(void)
{
    const int ram = mt_hm_region("ram");
    mt_hm_open(ram);
    mt_click_mark("hm.reset_region");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_mh_calls.reset_region, "Reset Region must ask first");
    TEST_ASSERT_NOT_NULL_MESSAGE(ImGui::GetTopMostPopupModal(), "the question is open");
    mt_key(ImGuiKey_Escape, false);
    mt_frames(2);
    TEST_ASSERT_EQUAL_INT(0, s_mh_calls.reset_region);
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showMemoryHeatmapWindow, "Esc in the question keeps the window open");
    mt_click_mark("hm.reset_region");
    mt_frames(3);
    mt_click_mark("ui.modal_ok");
    TEST_ASSERT_EQUAL_INT(1, s_mh_calls.reset_region);
    TEST_ASSERT_EQUAL_INT(ram, s_mh_calls.last_region);

    mhmap_window_test_request(MHMAP_WINDOW_TEST_CONFIRM_RESET_ALL);
    mt_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_mh_calls.reset, "Reset All must ask first");
    mt_frames(3);
    mt_click_mark("ui.modal_ok");
    TEST_ASSERT_EQUAL_INT(1, s_mh_calls.reset);
}

/**
 * @brief 11b: seznam regionů ukazuje počet aktivních buněk; skrytý vybraný region předá výběr prvnímu viditelnému.
 *
 * Počty nevybraných regionů se obnovují nejvýš MHMAP_LIST_COUNTS_PERIOD
 * (průchod všemi viditelnými regiony každý snímek by u Memextu stál
 * 524 288 buněk); vybraný region má počet čerstvý.
 */
static void test_heatmap_list_counts(void)
{
    const int ram = mt_hm_region("ram");
    const int rom = mt_hm_region("rom-lower");
    TEST_ASSERT_TRUE(ram >= 0 && rom >= 0);
    st_MHMAP_CELL *rc = mt_hm_cells(ram);
    st_MHMAP_CELL *oc = mt_hm_cells(rom);
    for (int i = 0; i < 5; i++) rc[100 + i].r = 1;
    for (int i = 0; i < 3; i++) oc[10 + i].x = 2;
    mt_hm_open(0);
    TEST_ASSERT_EQUAL_UINT(5, (unsigned)mhmap_window_test_list_count(ram));
    TEST_ASSERT_EQUAL_UINT(3, (unsigned)mhmap_window_test_list_count(rom));
    rc[200].w = 1;
    mt_frames_dt(3, 0.2f);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(6, (unsigned)mhmap_window_test_list_count(ram), "counts refresh after the period");

    /* vybraný region skrytý přes View > Regions: výběr přejde na první viditelný */
    g_mhmap_window.selected_region_idx = ram;
    g_mhmap_window.region_visibility_mask &= ~(1u << ram);
    mt_frames(2);
    TEST_ASSERT_EQUAL_INT(0, g_mhmap_window.selected_region_idx);
    g_mhmap_window.region_visibility_mask |= (1u << ram);
    for (int i = 0; i < 5; i++) rc[100 + i].r = 0;
    rc[200].w = 0;
    for (int i = 0; i < 3; i++) oc[10 + i].x = 0;
}

/**
 * @brief 11b: Esc zavře rozbalenou nabídku okna, okno zůstane; další Esc zavře okno.
 *
 * Dřív okno Esc nezavíralo (V202).
 */
static void test_heatmap_esc(void)
{
    mt_hm_open(0);
    mt_click_mark("hm.menu_view");
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "the View menu is open");
    mt_key(ImGuiKey_Escape, false);
    mt_frames(2);
    TEST_ASSERT_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showMemoryHeatmapWindow, "Esc closing the menu keeps the window open");
    mt_key(ImGuiKey_Escape, false);
    TEST_ASSERT_FALSE_MESSAGE(s_gui.showMemoryHeatmapWindow, "Esc closes the window");
}

/** @brief Adresář dočasného exportu heatmapy (S5 Z2). */
#define MT_HM_EXPORT_DIR "test_d11_hm_export"

/** @brief Smaže soubory adresáře MT_HM_EXPORT_DIR a adresář sám. */
static void mt_hm_export_cleanup(void)
{
    GDir *d = g_dir_open(MT_HM_EXPORT_DIR, 0, NULL);
    if (!d) return;
    const gchar *name;
    while ((name = g_dir_read_name(d)) != NULL) {
        gchar *p = g_build_filename(MT_HM_EXPORT_DIR, name, NULL);
        remove(p);
        g_free(p);
    }
    g_dir_close(d);
    g_rmdir(MT_HM_EXPORT_DIR);
}

/**
 * @brief S5 Z2: import vlastního exportu heatmapy projde a načte stejná data.
 *
 * Zkouška myší po S4 (files 40): import souboru, který okno právě
 * exportovalo, skončil "Unsupported format version (need 2).". Export
 * (json-glib s pretty výstupem) píše "format_version" : 2 s mezerou před
 * dvojtečkou, kontrola importu hledala jen "format_version": 2.
 */
static void test_heatmap_import_own_export(void)
{
    mhmap_window_state_init();
    mt_hm_export_cleanup();
    size_t count = 0;
    const st_MHMAP_EXPORT_REGION *regions = mhmap_get_export_regions(&count);
    TEST_ASSERT_TRUE(count > 0);
    st_MHMAP_CELL *cells = (st_MHMAP_CELL *)regions[0].buffer;
    memset(cells, 0, regions[0].size_bytes);
    cells[0x1234].r = 5;
    cells[0x1234].x = 9;

    const char *meta = MT_HM_EXPORT_DIR "/own.json";
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, mhmap_export(meta), "mhmap_export");
    memset(cells, 0, regions[0].size_bytes);

    const char *status = NULL;
    const int rc = mhmap_window_test_import(meta, &status);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, rc, status ? status : "(no status)");
    TEST_ASSERT_TRUE(g_mhmap_window.have_import);
    TEST_ASSERT_EQUAL_INT(MHMAP_WINDOW_DATA_IMPORTED, g_mhmap_window.data_source);
    const ptrdiff_t off = (const uint8_t *)regions[0].buffer - (const uint8_t *)&g_mhmap;
    const st_MHMAP_CELL *imp = (const st_MHMAP_CELL *)((const uint8_t *)g_mhmap_window.import_data + off);
    TEST_ASSERT_EQUAL_UINT32(5, imp[0x1234].r);
    TEST_ASSERT_EQUAL_UINT32(9, imp[0x1234].x);
    TEST_ASSERT_EQUAL_UINT32(0, imp[0x1233].r);

    mt_hm_export_cleanup();
    mhmap_window_state_init();
}

/** @brief Kódy, které Char Inserter poslal zpětnému volání testu (ci_test_emit()). */
static int s_ci_emitted[8];
/** @brief Počet položek s_ci_emitted. */
static int s_ci_emit_count = 0;

/**
 * @brief Zpětné volání Char Inserteru v testu: zapamatuje kód znaku.
 * @param byte     Kód znaku.
 * @param userdata Nepoužito.
 */
static void ci_test_emit(uint8_t byte, void *userdata)
{
    (void)userdata;
    if (s_ci_emit_count < 8) s_ci_emitted[s_ci_emit_count] = byte;
    s_ci_emit_count++;
}

/**
 * @brief Najede myší na prvek označený ui_test_mark() a nechá ji tam (dva snímky).
 * @param mark Jméno značky.
 */
static void mt_hover_mark(const char *mark)
{
    const ImVec4 r = ui_test_rect(mark);
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, mark);
    ImGui::GetIO().AddMousePosEvent((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
    mt_frames(2);
}

/**
 * @brief 11a: Char Inserter v rámu okna nástroje: výchozí velikost, karta cíle, kód znaku ve stavovém řádku, klik, Esc.
 *
 * Cíl zpětného volání (jako [+] v hledání); kód znaku pod myší ukazuje
 * stavový řádek (dřív jen bublina); klik pošle kód cíli; Esc s fokusem
 * v okně ho zavře.
 */
static void test_char_inserter_window(void)
{
    s_ci_emit_count = 0;
    membrowser_char_inserter_open_for_callback(ci_test_emit, NULL, "Test pattern", -1);
    mt_frames(3);
    ImGuiWindow *w = ImGui::FindWindowByName("###mb_char_inserter");
    TEST_ASSERT_NOT_NULL(w);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, CI_WIN_W, w->Size.x, "default width at scale 1.0");
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, CI_WIN_H, w->Size.y, "default height at scale 1.0");
    TEST_ASSERT_FALSE_MESSAGE(w->ScrollbarY, "the grid must fit the default size");
    TEST_ASSERT_FALSE(w->ScrollbarX);
    const ImVec4 tr = ui_test_rect("ci.target");
    TEST_ASSERT_TRUE_MESSAGE(tr.z > tr.x, "the target card names the target");

    mt_hover_mark("ci.cell_41");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(ui_table_tool_test_statusline_left(), "0x41"), ui_table_tool_test_statusline_left());
    mt_click_mark("ci.cell_41");
    TEST_ASSERT_EQUAL_INT(1, s_ci_emit_count);
    TEST_ASSERT_EQUAL_HEX8(0x41, s_ci_emitted[0]);

    /* klik dal oknu fokus: Esc ho zavře */
    mt_key(ImGuiKey_Escape, false);
    TEST_ASSERT_FALSE_MESSAGE(s_gui.showMembrowserCharInserter, "Esc closes the Char Inserter");
}

/**
 * @brief 11a: cíl jen pro čtení (Edit vypnutý): štítek Read only, klik nic nezapíše, kód znaku je vidět; s Edit klik zapíše.
 *
 * Dřív byla mřížka bez zapisovatelného cíle celá zakázaná, takže kódy
 * znaků nešly ani prohlížet (V188).
 */
static void test_char_inserter_read_only_target(void)
{
    mt_main_ready(0x2000, false);
    const uint8_t before = mt_peek(0x2000);
    membrowser_char_inserter_open(0);
    mt_frames(3);
    const ImVec4 ro = ui_test_rect("ci.readonly");
    TEST_ASSERT_TRUE_MESSAGE(ro.z > ro.x, "the card shows the read-only label");
    mt_hover_mark("ci.cell_41");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(ui_table_tool_test_statusline_left(), "0x41"), "the code is visible without a writable target");
    mt_click_mark("ci.cell_41");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(before, mt_peek(0x2000), "a read-only target must not be written");
    TEST_ASSERT_EQUAL_HEX32(0x2000, mt_cursor(0));

    /* Edit zapnutý: klik zapíše a posune kurzor */
    mt_main_ready(0x2000, true);
    mt_frames(2);
    const ImVec4 wr = ui_test_rect("ci.writable");
    TEST_ASSERT_TRUE_MESSAGE(wr.z > wr.x, "the card shows that Edit is on");
    mt_click_mark("ci.cell_41");
    TEST_ASSERT_EQUAL_HEX8(0x41, mt_peek(0x2000));
    TEST_ASSERT_EQUAL_HEX32(0x2001, mt_cursor(0));
    s_gui.showMemoryBrowserWindow = false;
}

/* ================================================================
 * Memory Diff
 * ================================================================ */

/**
 * @brief 11a: Memory Diff v rámu okna: výchozí velikost, prázdný stav bez snímku B, Only changed rows, Esc.
 *
 * Výchozí stav (A živě, B bez snímku) ukazoval celou paměť jako změněnou
 * (V190); nově prázdný stav s návodem. Only changed rows skryje řádky bez
 * rozdílu a seznam řádků se sestavuje jen při změně dat.
 */
static void test_diff_window_only_changed(void)
{
    membrowser_diff_window_test_set_only_changed(false);
    s_gui.showMemoryDiffWindow = true;
    mt_frames(3);
    ImGuiWindow *w = ImGui::FindWindowByName("###mb_diff_main");
    TEST_ASSERT_NOT_NULL(w);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, MB_DIFF_WIN_W, w->Size.x, "default width at scale 1.0");
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, MB_DIFF_WIN_H, w->Size.y, "default height at scale 1.0");
    TEST_ASSERT_EQUAL_STRING("No snapshot of B yet", ui_table_tool_test_empty_title());

    /* A a B po 4096 bajtech, rozdíly v řádcích 2, 3 a 100 */
    static uint8_t a[4096], b[4096];
    memset(a, 0, sizeof(a));
    memset(b, 0, sizeof(b));
    b[0x21] = 1;
    b[0x3F] = 2;
    b[100 * 16] = 3;
    membrowser_diff_window_test_set_snapshot(0, a, sizeof(a));
    membrowser_diff_window_test_set_snapshot(1, b, sizeof(b));
    mt_frames(2);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(256, membrowser_diff_window_test_view_rows(), "all 256 rows");
    TEST_ASSERT_FALSE_MESSAGE(ui_table_tool_test_toolbar_compact(), "the toolbar must fit at the default width");

    mt_click_mark("diff.only_changed");
    TEST_ASSERT_TRUE(membrowser_diff_window_test_only_changed());
    /* [0-1 skryto] 2 3 [4-99 skryto] 100 [101-255 skryto] */
    TEST_ASSERT_EQUAL_UINT32(6, membrowser_diff_window_test_view_rows());
    const uint32_t builds = membrowser_diff_window_test_index_builds();
    mt_frames(5);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(builds, membrowser_diff_window_test_index_builds(), "unchanged data must not rebuild the row list");

    b[200 * 16] = 9;
    membrowser_diff_window_test_set_snapshot(1, b, sizeof(b));
    mt_frames(2);
    TEST_ASSERT_EQUAL_UINT32(8, membrowser_diff_window_test_view_rows());
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(builds + 1, membrowser_diff_window_test_index_builds(), "changed data rebuilds the row list once");

    /* klik na přepínač dal oknu fokus: Esc ho zavře */
    mt_key(ImGuiKey_Escape, false);
    TEST_ASSERT_FALSE_MESSAGE(s_gui.showMemoryDiffWindow, "Esc closes the Memory Diff");
    membrowser_diff_window_test_set_only_changed(false);
}

/**
 * @brief 11a: A živě (Logical Z80), B snímek tlačítkem Take Snapshot; zápis do paměti se ve výpisu ukáže jako změna.
 */
static void test_diff_window_live_against_snapshot(void)
{
    membrowser_diff_window_test_set_only_changed(true);
    membrowser_diff_window_test_set_snapshot(0, NULL, 0);
    membrowser_diff_window_test_set_snapshot(1, NULL, 0);
    s_gui.showMemoryDiffWindow = true;
    mt_frames(3);
    TEST_ASSERT_EQUAL_STRING("No snapshot of B yet", ui_table_tool_test_empty_title());
    mt_click_mark("diff.snap_b");
    mt_frames(2);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("No changed bytes", ui_table_tool_test_empty_title(), "A live and a fresh snapshot B are the same");

    st_REGION_DESC r;
    TEST_ASSERT_TRUE(dbgapi_regions_find_kind(REGION_KIND_LOGICAL, 0, &r));
    uint8_t v = (uint8_t)(mt_peek(0x2010) ^ 0xFF);
    TEST_ASSERT_EQUAL_INT(1, dbgapi_regions_write(r.id, 0x2010, &v, 1));
    mt_frames(2);
    /* [0x000-0x200 skryto] řádek 0x201 [zbytek skryto] */
    TEST_ASSERT_EQUAL_UINT32(3, membrowser_diff_window_test_view_rows());
    v ^= 0xFF;
    TEST_ASSERT_EQUAL_INT(1, dbgapi_regions_write(r.id, 0x2010, &v, 1));
    membrowser_diff_window_test_set_only_changed(false);
}

/** @brief Klíč souborového dialogu exportu Memory Diff (MB_DIFF_EXPORT_KEY v membrowser_diff_window.cpp). */
#define MT_DIFF_EXPORT_KEY "MembrowserDiffExportFch"

/**
 * @brief S4 Z1: klik na Export... otevře souborový dialog exportu jako modál; Esc ho zavře a okno nechá.
 *
 * Zkouška myší 11a (snímek 16): po kliku se dialog neukázal a následný
 * Esc zavřel celé okno.
 */
static void test_diff_export_opens_dialog(void)
{
    membrowser_diff_window_test_set_only_changed(false);
    static uint8_t a[256], b[256];
    memset(a, 0, sizeof(a));
    memset(b, 0, sizeof(b));
    b[3] = 7;
    membrowser_diff_window_test_set_snapshot(0, a, sizeof(a));
    membrowser_diff_window_test_set_snapshot(1, b, sizeof(b));
    s_gui.showMemoryDiffWindow = true;
    mt_frames(3);
    mt_click_mark("diff.export");
    mt_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(ImGuiFileDialog::Instance()->IsOpened(MT_DIFF_EXPORT_KEY), "Export... must open the file dialog");
    TEST_ASSERT_NOT_NULL_MESSAGE(ImGui::GetTopMostPopupModal(), "the file dialog is a modal");

    mt_key(ImGuiKey_Escape, false);
    mt_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showMemoryDiffWindow, "Esc in the file dialog keeps the Memory Diff open");
    if (ImGuiFileDialog::Instance()->IsOpened()) ImGuiFileDialog::Instance()->Close();
    mt_frames(2);
    membrowser_diff_window_test_set_snapshot(0, NULL, 0);
    membrowser_diff_window_test_set_snapshot(1, NULL, 0);
    s_gui.showMemoryDiffWindow = false;
}

/** @brief Dočasný soubor exportu Memory Diff (S5 Z1). */
#define MT_DIFF_EXPORT_FILE "test_d11_diff_export.txt"

/**
 * @brief Přečte celý malý textový soubor do bufferu.
 * @param path Cesta.
 * @param[out] out Buffer (ukončený nulou).
 * @param cap Kapacita @p out.
 * @return true = soubor existuje a je přečtený.
 */
static bool mt_read_text(const char *path, char *out, size_t cap)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    const size_t n = fread(out, 1, cap - 1, f);
    out[n] = 0;
    fclose(f);
    return true;
}

/**
 * @brief S5 Z1: Export... je zakázaný, dokud strana B nemá data; hlavička exportu počítá jako okno.
 *
 * Zkouška myší po S4 (diff-export 11): bez snímku B se export dal spustit
 * a soubor měl v hlavičce "Changed: 65536 of 0 bytes", zatímco okno
 * ukazovalo "Changed -". Hlavička teď bere jmenovatel z total_bytes (delší
 * zdroj) a procento z membrowser_diff_changed_percent(), stejně jako pruh
 * souhrnu okna.
 */
static void test_diff_export_needs_data(void)
{
    membrowser_diff_window_test_set_only_changed(false);
    static uint8_t a[256], b[128];
    memset(a, 0, sizeof(a));
    memset(b, 0, sizeof(b));
    b[3] = 7;
    membrowser_diff_window_test_set_snapshot(0, a, sizeof(a));
    membrowser_diff_window_test_set_snapshot(1, NULL, 0);
    s_gui.showMemoryDiffWindow = true;
    mt_frames(3);

    const char *why = membrowser_diff_window_test_export_blocked();
    TEST_ASSERT_NOT_NULL_MESSAGE(why, "Export... must be disabled while B has no snapshot");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(why, "snapshot of B"), why);
    mt_click_mark("diff.export");
    mt_frames(2);
    TEST_ASSERT_FALSE_MESSAGE(ImGuiFileDialog::Instance()->IsOpened(MT_DIFF_EXPORT_KEY), "disabled Export... must not open the dialog");
    if (ImGuiFileDialog::Instance()->IsOpened()) ImGuiFileDialog::Instance()->Close();
    remove(MT_DIFF_EXPORT_FILE);
    TEST_ASSERT_FALSE_MESSAGE(membrowser_diff_window_test_export(MT_DIFF_EXPORT_FILE), "export without B must be refused");
    char text[1024];
    TEST_ASSERT_FALSE_MESSAGE(mt_read_text(MT_DIFF_EXPORT_FILE, text, sizeof(text)), "refused export must not create the file");
    /* odmítnutý export (dialog otevřený dřív, než data zmizela) ohlásí důvod modálem Export Error */
    mt_frames(2);
    TEST_ASSERT_NOT_NULL_MESSAGE(ImGui::GetTopMostPopupModal(), "refused export reports the reason in a modal");
    mt_key(ImGuiKey_Escape, false);
    mt_frames(2);
    TEST_ASSERT_NULL_MESSAGE(ImGui::GetTopMostPopupModal(), "Esc closes the Export Error modal");
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showMemoryDiffWindow, "Esc in the modal keeps the window open");

    /* B kratší než A: 1 změněný bajt ve společné části + 128 bajtů, které má jen A */
    membrowser_diff_window_test_set_snapshot(1, b, sizeof(b));
    mt_frames(2);
    TEST_ASSERT_NULL_MESSAGE(membrowser_diff_window_test_export_blocked(), "with both sources Export... is enabled");
    TEST_ASSERT_TRUE(membrowser_diff_window_test_export(MT_DIFF_EXPORT_FILE));
    TEST_ASSERT_TRUE(mt_read_text(MT_DIFF_EXPORT_FILE, text, sizeof(text)));
    char expect[128];
    snprintf(expect, sizeof(expect), "# Changed: %llu of %llu bytes (%.2f %%)\n", 129ULL, 256ULL, 129.0 / 256.0 * 100.0);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(text, expect), text);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(text, "# Source A size: 256, Source B size: 128\n"), text);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(text, "00000003: 00 -> 07\n"), text);

    remove(MT_DIFF_EXPORT_FILE);
    membrowser_diff_window_test_set_snapshot(0, NULL, 0);
    membrowser_diff_window_test_set_snapshot(1, NULL, 0);
    s_gui.showMemoryDiffWindow = false;
    mt_frames(2);
}

/**
 * @brief S5 Z2: Ctrl+A v dialogu pro jeden soubor neoznačí všechny položky a nepřepíše File Name.
 *
 * Zkouška myší po S4 (diff-export 09, files 38): Ctrl+A v dialogu
 * označilo všechny řádky seznamu, ačkoli všechny dialogy programu mají
 * countSelectionMax = 1; pole File Name dostalo "N files Selected"
 * a OK by pak pracovalo se souborem toho jména.
 */
static void test_file_dialog_ctrl_a_single(void)
{
    membrowser_diff_window_test_set_only_changed(false);
    static uint8_t a[64], b[64];
    memset(a, 0, sizeof(a));
    memset(b, 1, sizeof(b));
    membrowser_diff_window_test_set_snapshot(0, a, sizeof(a));
    membrowser_diff_window_test_set_snapshot(1, b, sizeof(b));
    s_gui.showMemoryDiffWindow = true;
    mt_frames(3);
    mt_click_mark("diff.export");
    mt_frames(2);
    TEST_ASSERT_TRUE(ImGuiFileDialog::Instance()->IsOpened(MT_DIFF_EXPORT_KEY));
    mt_key(ImGuiKey_A, true);
    mt_frames(2);
    const size_t selected = ImGuiFileDialog::Instance()->GetSelection().size();
    const std::string name = ImGuiFileDialog::Instance()->GetCurrentFileName();
    if (ImGuiFileDialog::Instance()->IsOpened()) ImGuiFileDialog::Instance()->Close();
    mt_frames(2);
    membrowser_diff_window_test_set_snapshot(0, NULL, 0);
    membrowser_diff_window_test_set_snapshot(1, NULL, 0);
    s_gui.showMemoryDiffWindow = false;
    mt_frames(2);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, (unsigned)selected, "Ctrl+A must not select files in a single-file dialog");
    TEST_ASSERT_NULL_MESSAGE(strstr(name.c_str(), "files Selected"), name.c_str());
}

/** @brief Cesta dočasného INI pro test přepínače Only changed rows. */
#define MT_DIFF_INI "test_d11_diff.ini"

/**
 * @brief 11a: přepínač Only changed rows se uloží do [MEMORY_DIFF_WINDOW] a po startu načte.
 */
static void test_diff_only_changed_saved(void)
{
    membrowser_diff_window_test_set_only_changed(true);
    {
        st_CFGROOT *r = cfgroot_new(MT_DIFF_INI);
        st_CFGMODULE *m = cfgroot_register_new_module(r, (char *)"MEMORY_DIFF_WINDOW");
        membrowser_diff_window_register_persistence(m);
        /* registrace propaguje výchozí hodnotu: nastavit znovu */
        membrowser_diff_window_test_set_only_changed(true);
        FILE *fp = baseui_tools_file_open(MT_DIFF_INI, "w");
        TEST_ASSERT_NOT_NULL(fp);
        r->ini_fp = fp;
        cfgmodule_save(m);
        fclose(fp);
        r->ini_fp = NULL;
        cfgroot_destroy(r);
    }
    membrowser_diff_window_test_set_only_changed(false);
    {
        st_CFGROOT *r = cfgroot_new(MT_DIFF_INI);
        st_CFGMODULE *m = cfgroot_register_new_module(r, (char *)"MEMORY_DIFF_WINDOW");
        membrowser_diff_window_register_persistence(m);
        cfgmodule_parse(m);
        cfgmodule_propagate(m);
        cfgroot_destroy(r);
    }
    TEST_ASSERT_TRUE_MESSAGE(membrowser_diff_window_test_only_changed(), "Only changed rows must be restored from the INI");
    char *lp = baseui_tools_file_name_locale_from_utf8(MT_DIFF_INI);
    if (lp) {
        remove(lp);
        baseui_tools_mem_free(lp);
    }
    membrowser_diff_window_test_set_only_changed(false);
}

/* ================================================================
 * Memory Browser po přestavbě (krok 11c)
 * ================================================================ */

/**
 * @brief Otevře hlavní Memory Browser na adrese regionu s výchozími panely (zavřené panely, 16 bajtů na řádek, Edit vypnutý).
 * @param kind Druh regionu (REGION_KIND_*).
 * @param addr Adresa kurzoru v regionu.
 */
static void mt_mb_open(int kind, uint32_t addr)
{
    s_gui.showMemoryBrowserWindow = true;
    membrowser_window_show_at(kind, 0, addr);
    st_MEMBROWSER_STATE *st = membrowser_window_test_state(0);
    TEST_ASSERT_NOT_NULL(st);
    st->edit_enabled = false;
    st->search_panel_open = false;
    st->regions_panel_open = false;
    st->layers_panel_open = false;
    st->bytes_per_row = 16;
    mt_mouse_away();
    mt_frames(4);
}

/**
 * @brief Klikne doprostřed obdélníku (x0, y0, x1, y1).
 * @param r Obdélník v souřadnicích obrazovky.
 */
static void mt_click_rect(ImVec4 r)
{
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, "empty rectangle");
    mt_click_at((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
}

/**
 * @brief Je otevřený popup (modál), jehož jméno okna obsahuje daný text?
 * @param part Část jména ("mb_fill_dialog").
 * @return true = ano.
 */
static bool mt_popup_named(const char *part)
{
    for (const ImGuiPopupData &p : GImGui->OpenPopupStack) {
        if (p.Window && strstr(p.Window->Name, part)) return true;
    }
    return false;
}

/**
 * @brief Otevře nabídku okna (značka nabídky) a klikne na její položku (značka položky).
 * @param menu Značka nabídky ("mb.menu_edit").
 * @param item Značka položky ("mb.edit_fill").
 */
static void mt_menu_click(const char *menu, const char *item)
{
    mt_click_mark(menu);
    mt_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), menu);
    mt_click_mark(item);
    mt_frames(2);
}

/**
 * @brief 11c: okno má nabídky File, Edit, View a jednu řadu nástrojů; výchozí velikost.
 *
 * Dřív tři řady lišty s oddělovači "|" a bez nabídek (V177).
 */
static void test_mb_window_menus_toolbar(void)
{
    mt_mb_open(REGION_KIND_LOGICAL, 0x1000);
    ImGuiWindow *w = ImGui::FindWindowByName("###mb_main");
    TEST_ASSERT_NOT_NULL(w);
    TEST_ASSERT_TRUE_MESSAGE((w->Flags & ImGuiWindowFlags_MenuBar) != 0, "the window has a menu bar");
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, MB_WIN_W, w->Size.x, "default width at scale 1.0");
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, MB_WIN_H, w->Size.y, "default height at scale 1.0");
    TEST_ASSERT_FALSE_MESSAGE(w->ScrollbarY, "no window scrollbar");
    TEST_ASSERT_FALSE(w->ScrollbarX);
    const char *const menus[] = { "mb.menu_file", "mb.menu_edit", "mb.menu_view" };
    for (const char *m : menus) TEST_ASSERT_TRUE_MESSAGE(mt_mark_exists(m), m);
    const char *const bar[] = { "mb.region_combo", "mb.goto", "mb.goto_go", "mb.edit_toggle", "mb.search_btn" };
    const float y0 = ui_test_rect(bar[0]).y;
    for (const char *m : bar) {
        TEST_ASSERT_TRUE_MESSAGE(mt_mark_exists(m), m);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, y0, ui_test_rect(m).y, m);
    }
    /* stránky a přepínače panelů jsou od S19 v řádku nabídky (test_s19_menubar_controls) */
    const char *const menu_right[] = { "mb.page_prev", "mb.page_next", "mb.regions_toggle", "mb.layers_toggle" };
    for (const char *m : menu_right) {
        TEST_ASSERT_TRUE_MESSAGE(mt_mark_exists(m), m);
        TEST_ASSERT_TRUE_MESSAGE(ui_test_rect(m).w <= y0, m);
    }

    /* přepínače lišty mění stav instance */
    st_MEMBROWSER_STATE *st = membrowser_window_test_state(0);
    mt_click_mark("mb.edit_toggle");
    TEST_ASSERT_TRUE_MESSAGE(st->edit_enabled, "Edit toggle turns Edit on");
    mt_click_mark("mb.edit_toggle");
    TEST_ASSERT_FALSE(st->edit_enabled);
    mt_click_mark("mb.layers_toggle");
    TEST_ASSERT_TRUE(st->layers_panel_open);
    /* od S19 se okno po otevření panelu samo rozšíří a prvky vpravo se posunou: nechat ustálit */
    mt_frames(6);
    mt_click_mark("mb.regions_toggle");
    TEST_ASSERT_TRUE(st->regions_panel_open);
    mt_frames(6);

    /* nabídka View: panely, ASCII sloupec, počet bajtů na řádek */
    mt_menu_click("mb.menu_view", "mb.view_layers");
    TEST_ASSERT_FALSE_MESSAGE(st->layers_panel_open, "View > Layers Panel hides the panel");
    mt_menu_click("mb.menu_view", "mb.view_ascii");
    TEST_ASSERT_FALSE_MESSAGE(st->ascii_column_visible, "View > ASCII Column hides the column");
    mt_menu_click("mb.menu_view", "mb.view_ascii");
    TEST_ASSERT_TRUE(st->ascii_column_visible);
    mt_click_mark("mb.menu_view");
    mt_frames(2);
    mt_hover_mark("mb.view_bpr");
    mt_frames(2);
    mt_click_mark("mb.view_bpr_32");
    mt_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(32, st->bytes_per_row, "View > Bytes per Row > 32");
    /* volba položky nabídku zavře (Esc by teď zavřel okno) */
    TEST_ASSERT_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
    st->bytes_per_row = 16;
    st->regions_panel_open = false;

    /* nabídka Edit: Edit Mode */
    mt_menu_click("mb.menu_edit", "mb.edit_mode");
    TEST_ASSERT_TRUE_MESSAGE(st->edit_enabled, "Edit > Edit Mode turns Edit on");
    st->edit_enabled = false;
    mt_frames(2);
}

/**
 * @brief 11c: Go to přijme hex i desítkovou adresu, skočí až po Enter nebo Go; šipky stránek posunou o 16 řádků.
 *
 * Pole DEC zůstává (parser pole adres desítkový zápis s předponou nezná):
 * jedna hodnota ve dvou polích ui_hexdec_field().
 */
static void test_mb_goto_and_pages(void)
{
    mt_mb_open(REGION_KIND_LOGICAL, 0x0100);
    ImVec4 hex, dec;
    ui_widgets_test_hexdec_rects(&hex, &dec);
    mt_click_rect(dec);
    ImGui::GetIO().AddInputCharactersUTF8("4660");
    mt_frames(2);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0x0100, mt_cursor(0), "typing alone must not jump");
    mt_key(ImGuiKey_Enter, false);
    mt_frames(2);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0x1234, mt_cursor(0), "decimal 4660 + Enter jumps to 0x1234");

    ui_widgets_test_hexdec_rects(&hex, &dec);
    mt_click_rect(hex);
    ImGui::GetIO().AddInputCharactersUTF8("2000");
    mt_frames(2);
    mt_key(ImGuiKey_Enter, false);
    mt_frames(2);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0x2000, mt_cursor(0), "hex 2000 + Enter jumps to 0x2000");

    /* tlačítko Go skočí na hodnotu v poli */
    membrowser_window_test_state(0)->goto_addr = 0x0300;
    mt_frames(1);
    mt_click_mark("mb.goto_go");
    TEST_ASSERT_EQUAL_HEX32(0x0300, mt_cursor(0));

    /* stránka = 16 řádků po 16 bajtech */
    mt_click_mark("mb.page_next");
    TEST_ASSERT_EQUAL_HEX32(0x0400, mt_cursor(0));
    mt_click_mark("mb.page_prev");
    TEST_ASSERT_EQUAL_HEX32(0x0300, mt_cursor(0));
    mt_click_mark("mb.page_prev");
    TEST_ASSERT_EQUAL_HEX32(0x0200, mt_cursor(0));
}

/**
 * @brief 11c: region jen pro čtení: přepínač Edit, F2, Load BIN, Fill a zápis bajtu jsou zakázané.
 *
 * Dřív byl Load BIN povolený i pro region jen pro čtení (chyba až po výběru
 * souboru a rozsahu) a Fill at cursor... skončil chybou až po Apply.
 */
static void test_mb_read_only_region(void)
{
    mt_mb_open(REGION_KIND_ROM_LOWER, 0x0010);
    st_MEMBROWSER_STATE *st = membrowser_window_test_state(0);
    TEST_ASSERT_EQUAL_INT(REGION_KIND_ROM_LOWER, st->current_key.kind);
    mt_click_mark("mb.hex_cursor");
    mt_key(ImGuiKey_F2, false);
    TEST_ASSERT_FALSE_MESSAGE(st->edit_enabled, "F2 must not turn Edit on in a read-only region");
    mt_click_mark("mb.edit_toggle");
    TEST_ASSERT_FALSE_MESSAGE(st->edit_enabled, "the Edit toggle is disabled in a read-only region");
    mt_menu_click("mb.menu_edit", "mb.edit_mode");
    TEST_ASSERT_FALSE_MESSAGE(st->edit_enabled, "Edit > Edit Mode is disabled in a read-only region");
    mt_key(ImGuiKey_Escape, false);

    mt_menu_click("mb.menu_file", "mb.file_load");
    TEST_ASSERT_FALSE_MESSAGE(ImGuiFileDialog::Instance()->IsOpened("MembrowserLoadFch"), "Load BIN... is disabled in a read-only region");
    mt_key(ImGuiKey_Escape, false);
    mt_menu_click("mb.menu_edit", "mb.edit_fill");
    TEST_ASSERT_FALSE_MESSAGE(mt_popup_named("mb_fill_dialog"), "Fill at Cursor... is disabled in a read-only region");
    mt_key(ImGuiKey_Escape, false);
    mt_frames(2);
    membrowser_window_show_at(REGION_KIND_LOGICAL, 0, 0x0100);
    mt_frames(3);
}

/**
 * @brief Je obdélník značky uvnitř okna (souřadnice obrazovky)?
 * @param mark Jméno značky.
 * @param w    Okno.
 * @return true = značka existuje a leží v okně.
 */
static bool mt_mark_in_window(const char *mark, const ImGuiWindow *w)
{
    const ImVec4 r = ui_test_rect(mark);
    return r.z > r.x && r.x >= w->Pos.x && r.z <= w->Pos.x + w->Size.x && r.y >= w->Pos.y && r.w <= w->Pos.y + w->Size.y;
}

/**
 * @brief 11c: nově otevřené okno s kurzorem daleko od začátku regionu odroluje na kurzor hned po otevření.
 *
 * Dřív první kreslení tabulky (výška obsahu ještě neznámá, posun nejvýš 0)
 * zapsalo řádek kurzoru jako vyřízený a pohled zůstal na začátku regionu
 * (zjištění 11-0, tehdy hypotéza pro aplikaci).
 */
static void test_mb_first_draw_scrolls_to_cursor(void)
{
    mt_persist_instance(1, 0x0800);
    s_gui.showMemoryBrowserWindowExtra[0] = true;
    mt_frames(4);
    ImGuiWindow *tw = mt_hex_table_window("mb_2");
    TEST_ASSERT_NOT_NULL(tw);
    TEST_ASSERT_TRUE_MESSAGE(tw->Scroll.y > 0.0f, "the new window must scroll to its cursor");
    TEST_ASSERT_TRUE_MESSAGE(mt_mark_in_window("mb.hex_cursor", tw->RootWindow), "the cursor byte is visible in Memory Browser #2");
    s_gui.showMemoryBrowserWindowExtra[0] = false;
    mt_frames(2);
}

/**
 * @brief 11c: hlášky stavového řádku patří instanci, ve které akce proběhla (dvě instance otevřené současně).
 *
 * Dřív byla hláška výplně a undo i chyba editace jedna pro všech pět
 * instancí: undo v okně #2 hlásilo i hlavní okno.
 */
static void test_mb_status_per_instance(void)
{
    mt_mb_open(REGION_KIND_LOGICAL, 0x0400);
    mt_persist_instance(1, 0x0500);
    s_gui.showMemoryBrowserWindowExtra[0] = true;
    mt_frames(4);
    ImGuiWindow *w2 = ImGui::FindWindowByName("###mb_2");
    TEST_ASSERT_NOT_NULL(w2);
    st_MEMBROWSER_STATE *st2 = membrowser_window_test_state(1);
    TEST_ASSERT_NOT_NULL(st2);
    membrowser_fill_dialog_clear_status(0);
    membrowser_hexview_clear_edit_error(0);

    /* okno #2: fokus kliknutím na bajt kurzoru (#2 se kreslí po hlavním, značka je jeho), Edit, zápis bajtu a Ctrl+Z */
    st2->edit_enabled = true;
    mt_frames(2);
    mt_click_mark("mb.hex_cursor");
    TEST_ASSERT_EQUAL_HEX32(0x0500, st2->cursor_addr);
    TEST_ASSERT_TRUE_MESSAGE(mt_edit_on(1), "Edit must be on in #2");
    TEST_ASSERT_TRUE_MESSAGE(GImGui->NavWindow && GImGui->NavWindow->RootWindow == w2, "#2 must have the focus");
    const uint8_t orig = mt_peek(0x0500);
    const uint8_t val = (uint8_t)(orig ^ 0x33);
    mt_hex_key(val >> 4);
    mt_hex_key(val & 15);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(val, mt_peek(0x0500), "hex keys in Memory Browser #2 write the byte");
    /* každý půlbajt je jedna úroveň undo: dvakrát Ctrl+Z vrátí původní bajt */
    mt_key(ImGuiKey_Z, true);
    mt_key(ImGuiKey_Z, true);
    TEST_ASSERT_EQUAL_HEX8(orig, mt_peek(0x0500));
    TEST_ASSERT_NOT_NULL_MESSAGE(membrowser_fill_dialog_last_status(1), "Ctrl+Z reports in Memory Browser #2");
    TEST_ASSERT_NULL_MESSAGE(membrowser_fill_dialog_last_status(0), "the undo of #2 must not show in the main Memory Browser");
    mt_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(mt_mark_in_window("mb.status_msg1", w2), "the message is in the status line of #2");

    /* chyba zápisu v #2 také jen v #2 */
    mt_emu_stop();
    mt_hex_key(5);
    mt_emu_start();
    TEST_ASSERT_NOT_NULL(membrowser_hexview_get_edit_error(1));
    TEST_ASSERT_NULL_MESSAGE(membrowser_hexview_get_edit_error(0), "the edit error of #2 must not show in the main Memory Browser");
    st2->edit_enabled = false;
    s_gui.showMemoryBrowserWindowExtra[0] = false;
    mt_frames(2);
}

/**
 * @brief 11c: panel hledání ze sdílených prvků; tabulka výsledků kreslí jen viditelné řádky; klik na výsledek přesune kurzor.
 *
 * Dřív panel hledání ze dvou řad holých tlačítek a tabulka výsledků bez
 * clipperu (všech 256 řádků každý snímek, V181).
 */
static void test_mb_search_panel(void)
{
    mt_mb_open(REGION_KIND_LOGICAL, 0x0100);
    st_MEMBROWSER_STATE *st = membrowser_window_test_state(0);
    st->search_type = MEMBROWSER_SEARCH_BYTES;
    mt_click_mark("mb.search_btn");
    mt_frames(2);
    TEST_ASSERT_TRUE(st->search_panel_open);
    const char *const marks[] = { "mb.search_type", "mb.search_hex", "mb.search_ascii", "mb.search_insert_char", "mb.search_history",
                                  "mb.search_next", "mb.search_prev", "mb.search_all", "mb.search_close", "mb.search_scope",
                                  "mb.search_case" };
    for (const char *m : marks) TEST_ASSERT_TRUE_MESSAGE(mt_mark_exists(m), m);

    /* 256 výsledků (strop MB_SEARCH_MAX_RESULTS): kreslí se jen viditelné řádky */
    for (int i = 0; i < MB_SEARCH_MAX_RESULTS; i++) {
        st_MB_SEARCH_HIT *h = &st->search_results[i];
        memset(h, 0, sizeof(*h));
        h->region_id = st->current_region_id;
        h->region_kind = REGION_KIND_LOGICAL;
        h->region_sub_id = 0;
        h->addr = (uint64_t)(0x1000 + i * 16);
        h->preview_len = 4;
    }
    st->search_results_count = MB_SEARCH_MAX_RESULTS;
    st->search_results_visible = 1;
    mt_frames(3);
    const int rows = membrowser_window_test_result_rows();
    TEST_ASSERT_TRUE_MESSAGE(rows > 0 && rows < 40, "the results table must draw only the visible rows");
    mt_click_mark("mb.search_result1");
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0x1010, mt_cursor(0), "a click on a result moves the cursor");
    /* klik těsně u společné hrany řádků vybere řádek pod myší, ne sousední */
    const float edge = ui_px(UI_TOOL_ROW_H);
    const ImVec4 r0 = ui_test_rect("mb.search_result0");
    const float x = (r0.x + r0.z) * 0.5f, boundary = (r0.y + r0.w) * 0.5f + edge * 0.5f;
    mt_click_at(x, boundary - 2.0f);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0x1000, mt_cursor(0), "a click just above the edge belongs to the upper row");
    mt_click_at(x, boundary + 2.0f);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0x1010, mt_cursor(0), "a click just below the edge belongs to the lower row");
    st->search_results_count = 0;
    st->search_results_visible = 0;
    st->search_panel_open = false;
    mt_frames(2);
}

/**
 * @brief Ukázala se v některém z @p n snímků (každý 0,1 s) bublina pole HEX hledání?
 * @param n Počet snímků.
 * @return true = bublina "HEX bytes: ..." se ukázala.
 */
static bool mt_hex_tip_seen(int n)
{
    bool seen = false;
    ImGui::GetIO().DeltaTime = 0.1f;
    for (int i = 0; i < n; i++) {
        mt_frame();
        const char *tip = ui_widgets_test_tooltip_text();
        if (tip && strstr(tip, "HEX bytes:")) seen = true;
    }
    ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
    return seen;
}

/**
 * @brief S5 Z5 V1: bublina pole HEX hledání jen při najetí myší, ne po celou dobu fokusu v poli.
 *
 * Zkouška myší po 11c (smoke-a 05, smoke-b 02 až 08): po otevření panelu
 * hledání (fokus v poli HEX) se bublina ukázala bez najetí a zakryla
 * Match Case. Fokus dává poli SetKeyboardFocusHere() a ImGui pak bere
 * prvek s fokusem klávesnice za "hovered" i pro bublinu.
 */
static void test_mb_search_hex_tooltip_hover_only(void)
{
    mt_mb_open(REGION_KIND_LOGICAL, 0x0100);
    st_MEMBROWSER_STATE *st = membrowser_window_test_state(0);
    st->search_type = MEMBROWSER_SEARCH_BYTES;
    st->search_pattern[0] = 0;

    /* klik na Search, myš zůstane na tlačítku (jako ve zkoušce) */
    const ImVec4 r = ui_test_rect("mb.search_btn");
    TEST_ASSERT_TRUE(r.z > r.x);
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
    mt_frame();
    io.AddMouseButtonEvent(0, true);
    mt_frame();
    io.AddMouseButtonEvent(0, false);
    mt_frame();
    TEST_ASSERT_TRUE(st->search_panel_open);
    /* psaní do pole (fokus klávesnice dostane pole v příštích snímcích) */
    mt_frames(2);
    io.AddInputCharacter('C');
    io.AddInputCharacter('3');
    const bool seen_click = mt_hex_tip_seen(12);
    TEST_ASSERT_EQUAL_STRING("C3", st->search_pattern);
    mt_mouse_away();
    st->search_panel_open = false;
    mt_frames(2);

    /* Ctrl+F s myší mimo okno */
    mt_key(ImGuiKey_F, true);
    TEST_ASSERT_TRUE(st->search_panel_open);
    const bool seen_ctrl_f = mt_hex_tip_seen(12);

    /* najetí myší na pole bublinu ukáže dál */
    const ImVec4 h = ui_test_rect("mb.search_hex");
    io.AddMousePosEvent((h.x + h.z) * 0.5f, (h.y + h.w) * 0.5f);
    const bool seen_hover = mt_hex_tip_seen(12);
    mt_mouse_away();
    st->search_panel_open = false;
    st->search_pattern[0] = 0;
    mt_frames(2);

    TEST_ASSERT_FALSE_MESSAGE(seen_click, "the HEX tooltip must not show without hover after a click on Search");
    TEST_ASSERT_FALSE_MESSAGE(seen_ctrl_f, "the HEX tooltip must not show without hover after Ctrl+F");
    TEST_ASSERT_TRUE_MESSAGE(seen_hover, "hovering the HEX field shows its tooltip");
}

/**
 * @brief 11c: hledání ve druhé instanci (dvě instance otevřené současně): Ctrl+F, vzor a Enter mění jen ji.
 */
static void test_mb_search_two_instances(void)
{
    mt_mb_open(REGION_KIND_LOGICAL, 0x0100);
    st_MEMBROWSER_STATE *st0 = membrowser_window_test_state(0);
    char main_pattern[MB_SEARCH_PATTERN_SIZE];
    snprintf(main_pattern, sizeof(main_pattern), "%s", st0->search_pattern);
    mt_persist_instance(1, 0x0200);
    s_gui.showMemoryBrowserWindowExtra[0] = true;
    mt_frames(4);
    st_MEMBROWSER_STATE *st2 = membrowser_window_test_state(1);
    TEST_ASSERT_NOT_NULL(st2);
    st2->search_type = MEMBROWSER_SEARCH_BYTES;
    st2->search_pattern[0] = '\0';
    mt_click_mark("mb.hex_cursor");
    TEST_ASSERT_EQUAL_HEX32(0x0200, st2->cursor_addr);
    mt_key(ImGuiKey_F, true);
    mt_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(st2->search_panel_open, "Ctrl+F in #2 opens its search panel");
    TEST_ASSERT_FALSE_MESSAGE(st0->search_panel_open, "Ctrl+F in #2 must not open the search of the main window");
    ImGui::GetIO().AddInputCharactersUTF8("C3");
    mt_frames(2);
    mt_key(ImGuiKey_Enter, false);
    mt_frames(3);
    TEST_ASSERT_EQUAL_STRING("C3", st2->search_pattern);
    TEST_ASSERT_TRUE_MESSAGE(st2->search_state != MEMBROWSER_SEARCH_STATE_IDLE, "Enter starts the search in #2");
    TEST_ASSERT_EQUAL_STRING_MESSAGE(main_pattern, st0->search_pattern, "the pattern of the main window must not change");
    s_gui.showMemoryBrowserWindowExtra[0] = false;
    mt_frames(2);
}

/**
 * @brief 11c: v čistém nastavení (INI bez klíče search_type) je typ hledání Bytes s polem textu a tlačítkem vložení znaku.
 *
 * Dřív výchozí hodnota klíče v INI byla 0 (Byte sequence) a přebila výchozí
 * stav instance, takže tlačítko vložení znaku nebylo vidět (zjištění 11-0).
 */
static void test_mb_default_search_type(void)
{
    st_CFGROOT *r = cfgroot_new("test_d11_mb_default.ini");
    st_CFGMODULE *m = cfgroot_register_new_module(r, (char *)"MEMBROWSER_WINDOW_5");
    membrowser_state_register_persistence(m, 4);
    cfgmodule_propagate(m);
    cfgroot_destroy(r);
    st_MEMBROWSER_STATE st = membrowser_state_default(4);
    membrowser_state_apply_persisted(&st);
    TEST_ASSERT_EQUAL_INT_MESSAGE(MEMBROWSER_SEARCH_BYTES, st.search_type, "default search type in a clean INI");
}

/**
 * @brief 11c: panely regionů a vrstev: nadpisy, výběr regionu ve stromu, vrstvy se vzorkem barvy, šířky v logických px.
 *
 * Dřív strom bez nadpisu s barvami ImGui, vrstvy bez legendy barev
 * a šířky panelů ve skutečných px (po změně měřítka nesedí, V183).
 */
static void test_mb_panels(void)
{
    mt_mb_open(REGION_KIND_LOGICAL, 0x0100);
    st_MEMBROWSER_STATE *st = membrowser_window_test_state(0);
    st->regions_panel_open = true;
    st->layers_panel_open = true;
    st->regions_panel_width = 0;
    st->layers_panel_width = 0;
    st->layer_cdl_x = false;
    /* od S19 se okno ve výchozí šířce kvůli panelům samo rozšíří (pár snímků) */
    mt_frames(8);
    ImGuiWindow *w = ImGui::FindWindowByName("###mb_main");
    TEST_ASSERT_NOT_NULL(w);
    TEST_ASSERT_FALSE_MESSAGE(w->ScrollbarX, "both panels fit the window");
    TEST_ASSERT_TRUE_MESSAGE(st->regions_panel_width >= MB_REGIONS_PANEL_MIN_W && st->regions_panel_width <= MB_REGIONS_PANEL_MAX_W,
                             "the regions panel width is in logical px");
    TEST_ASSERT_TRUE_MESSAGE(st->layers_panel_width >= MB_LAYERS_PANEL_MIN_W && st->layers_panel_width <= MB_LAYERS_PANEL_MAX_W,
                             "the layers panel width is in logical px");
    const char *const marks[] = { "mb.region_sel", "mb.region_ram", "mb.layers_rec", "mb.layer_x", "mb.snap_take", "mb.snap_clear" };
    for (const char *m : marks) TEST_ASSERT_TRUE_MESSAGE(mt_mark_in_window(m, w), m);

    mt_click_mark("mb.layer_x");
    TEST_ASSERT_TRUE_MESSAGE(st->layer_cdl_x, "a click on the layer row turns the layer on");
    st->layer_cdl_x = false;
    mt_click_mark("mb.region_ram");
    TEST_ASSERT_EQUAL_INT_MESSAGE(REGION_KIND_RAM, st->current_key.kind, "a click in the tree selects User RAM");
    TEST_ASSERT_EQUAL_HEX32(0, st->cursor_addr);
    st->regions_panel_open = false;
    st->layers_panel_open = false;
    membrowser_window_show_at(REGION_KIND_LOGICAL, 0, 0x0100);
    mt_frames(2);
}

/**
 * @brief ID regionu (kind, sub_id) v současném výčtu jádra.
 * @param kind   Druh regionu.
 * @param sub_id Disambiguator.
 * @return ID, nebo -1.
 */
static int mt_region_id(int kind, int sub_id)
{
    int n = 0;
    st_REGION_DESC *r = dbgapi_regions_enumerate_dup(&n);
    int id = -1;
    for (int i = 0; i < n; i++) {
        if ((int)r[i].kind == kind && r[i].sub_id == sub_id) id = r[i].id;
    }
    g_free(r);
    return id;
}

/**
 * @brief 11c: Fill vyžádaný ve druhé instanci zapíše do jejího regionu a modál patří jí (dvě instance otevřené současně).
 *
 * Dřív žádost o výplň spotřebovala první kreslená instance (hlavní) a výplň
 * šla přes backend jejího regionu: Fill v okně #2 nad VRAM nezapsal nic (nebo
 * zapsal do regionu hlavního okna).
 */
static void test_mb_fill_in_second_instance(void)
{
    mt_mb_open(REGION_KIND_LOGICAL, 0x2100);
    const int plane = mt_region_id(REGION_KIND_VRAM_PHYS_PLANE, 0);
    TEST_ASSERT_TRUE(plane >= 0);
    uint8_t aa[16];
    memset(aa, 0xAA, sizeof(aa));
    TEST_ASSERT_EQUAL_INT(16, dbgapi_regions_write(plane, 0x0100, aa, 16));
    st_MEMBROWSER_STATE p = membrowser_state_default(1);
    p.current_key.kind = REGION_KIND_VRAM_PHYS_PLANE;
    p.current_key.sub_id = 0;
    p.cursor_addr = 0x0100;
    membrowser_state_save_to_persisted(&p);
    s_gui.showMemoryBrowserWindowExtra[0] = true;
    mt_frames(4);
    st_MEMBROWSER_STATE *st2 = membrowser_window_test_state(1);
    TEST_ASSERT_NOT_NULL(st2);
    st2->edit_enabled = true;
    mt_frames(2);
    ImGuiWindow *w2 = ImGui::FindWindowByName("###mb_2");
    TEST_ASSERT_NOT_NULL(w2);

    mt_menu_click("mb.menu_edit", "mb.edit_fill");
    mt_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(mt_popup_named("mb_fill_dialog"), "Fill at Cursor... opens the Fill dialog");
    ImGuiWindow *dlg = GImGui->OpenPopupStack.back().Window;
    TEST_ASSERT_NOT_NULL(dlg);
    TEST_ASSERT_TRUE_MESSAGE(dlg->ParentWindowForFocusRoute == w2 || dlg->ParentWindow == w2 || strstr(dlg->Name, "mb_2"),
                             "the Fill dialog belongs to Memory Browser #2");
    mt_key(ImGuiKey_Enter, false);
    mt_frames(2);
    TEST_ASSERT_FALSE_MESSAGE(mt_popup_named("mb_fill_dialog"), "Enter applies and closes the Fill dialog");
    uint8_t b[16];
    TEST_ASSERT_EQUAL_INT(16, dbgapi_regions_read(plane, 0x0100, b, 16));
    for (int i = 0; i < 16; i++) TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, b[i], "Fill (zeros, 16 bytes) in #2 writes into its VRAM plane");
    TEST_ASSERT_NOT_NULL_MESSAGE(membrowser_fill_dialog_last_status(1), "the Fill result is reported in #2");
    st2->edit_enabled = false;
    s_gui.showMemoryBrowserWindowExtra[0] = false;
    mt_frames(2);
}

/**
 * @brief Počet úrovní undo regionu Logical Z80.
 * @return Počet záznamů undo.
 */
static int mt_undo_levels_logical(void)
{
    int n = 0;
    membrowser_undo_stats(REGION_KIND_LOGICAL, 0, &n, NULL);
    return n;
}

/**
 * @brief S6 Z3: Fill a zápis bajtu do ROM v regionu Logical Z80 netvrdí zápis, který se neprovedl.
 *
 * Zkouška myší po S5 (V3, shots-d11c-s5-fill/08): Fill Zeros, Length 16
 * na 0x0000 (ROM v aktuální mapě) hlásil "Fill: 16 bytes written, undo
 * level available" a podtrhl 16 bajtů, hodnoty se ale nezměnily: zápis
 * regionu Logical jde přes sběrnici a ROM ho zahodí, jádro vrací počet
 * odeslaných bajtů. Stejně zápis bajtu psaním přidal úroveň undo
 * a značku upraveného bajtu bez hlášky. Kontrola: Fill v RAM (0x1200)
 * hlásí zápis jako dřív.
 */
static void test_mb_fill_and_edit_in_rom(void)
{
    /* dolní ROM na 0000h-0FFFh (jako test_dbgapi), mapa se po testu vrátí */
    const uint8_t saved_map = g_memory.map;
    g_memory.map |= MEMORY_MZ800_MAP_FLAG_ROM_0000;
    memory_reconnect_ram();
    TEST_ASSERT_EQUAL_INT(MEMMAP_KIND_ROM_LOW, memmap_query(0x0));

    mt_mb_open(REGION_KIND_LOGICAL, 0x0000);
    st_MEMBROWSER_STATE *st = membrowser_window_test_state(0);
    st->edit_enabled = true;
    mt_frames(2);
    uint8_t before[16];
    for (int i = 0; i < 16; i++) before[i] = mt_peek((uint32_t)i);
    membrowser_edited_clear_for_instance(0);
    membrowser_status_clear(0, MB_STATUS_SRC_NONE);
    const int undo0 = mt_undo_levels_logical();

    /* Fill Zeros, 16 bajtů na kurzoru 0x0000 */
    mt_menu_click("mb.menu_edit", "mb.edit_fill");
    mt_frames(2);
    TEST_ASSERT_TRUE(mt_popup_named("mb_fill_dialog"));
    mt_key(ImGuiKey_Enter, false);
    mt_frames(2);
    en_UI_STATUS tone = UI_STATUS_IDLE;
    const char *m = membrowser_status_get(0, NULL, &tone);
    char fill_msg[256];
    snprintf(fill_msg, sizeof(fill_msg), "%s", m ? m : "");
    const en_UI_STATUS fill_tone = tone;
    bool unchanged = true;
    for (int i = 0; i < 16; i++) unchanged = unchanged && (mt_peek((uint32_t)i) == before[i]);
    const int fill_marks = membrowser_edited_count_for_instance(0);
    const int fill_undo = mt_undo_levels_logical() - undo0;
    printf("fill in ROM: '%s' tone %d, marks %d, undo +%d\n", fill_msg, (int)fill_tone, fill_marks, fill_undo);

    /* zápis bajtu psaním: HEX, horní půlbajt na 0x0000 */
    membrowser_status_clear(0, MB_STATUS_SRC_NONE);
    st->cursor_addr = 0x0000;
    st->edit_mode = MEMBROWSER_EDIT_HEX;
    st->edit_nibble = 0;
    mt_frames(2);
    mt_key(before[0] >= 0x10 ? ImGuiKey_0 : ImGuiKey_1, false);
    mt_frames(2);
    tone = UI_STATUS_IDLE;
    m = membrowser_status_get(0, NULL, &tone);
    char edit_msg[256];
    snprintf(edit_msg, sizeof(edit_msg), "%s", m ? m : "");
    const en_UI_STATUS edit_tone = tone;
    const bool edit_unchanged = (mt_peek(0) == before[0]);
    const int edit_marks = membrowser_edited_count_for_instance(0);
    const int edit_undo = mt_undo_levels_logical() - undo0;
    const bool edit_stayed = (st->cursor_addr == 0x0000 && st->edit_nibble == 0);
    printf("edit in ROM: '%s' tone %d, marks %d, undo +%d, cursor 0x%04X nibble %d\n", edit_msg, (int)edit_tone, edit_marks, edit_undo,
           (unsigned)st->cursor_addr, st->edit_nibble);

    /* znak z Char Inserteru na kurzor (stejná cesta zápisu bajtu) */
    st->cursor_addr = 0x0000;
    const bool ci_ok = membrowser_window_write_byte_at_cursor(0, (uint8_t)(before[0] ^ 0xFF));
    const int ci_undo = mt_undo_levels_logical() - undo0;
    const int ci_marks = membrowser_edited_count_for_instance(0);
    const bool ci_stayed = (st->cursor_addr == 0x0000);
    printf("char inserter in ROM: ok %d, marks %d, undo +%d, cursor 0x%04X\n", ci_ok ? 1 : 0, ci_marks, ci_undo, (unsigned)st->cursor_addr);

    /* Fill přes hranici ROM a RAM (0x0FF8, 16 bajtů): varování s počtem zapsaných */
    const bool ram_page1 = (memmap_query(0x1) == MEMMAP_KIND_RAM);
    uint8_t aa[8];
    memset(aa, 0xAA, sizeof(aa));
    TEST_ASSERT_EQUAL_INT(8, dbgapi_regions_write(mt_region_id(REGION_KIND_LOGICAL, 0), 0x1000, aa, 8));
    membrowser_status_clear(0, MB_STATUS_SRC_NONE);
    st->cursor_addr = 0x0FF8;
    mt_frames(2);
    mt_menu_click("mb.menu_edit", "mb.edit_fill");
    mt_frames(2);
    mt_key(ImGuiKey_Enter, false);
    mt_frames(2);
    m = membrowser_status_get(0, NULL, &tone);
    char part_msg[256];
    snprintf(part_msg, sizeof(part_msg), "%s", m ? m : "");
    const en_UI_STATUS part_tone = tone;
    const bool part_ram = (mt_peek(0x1000) == 0x00 && mt_peek(0x1007) == 0x00);
    const int part_undo = mt_undo_levels_logical() - undo0;
    printf("fill across ROM/RAM: '%s' tone %d, undo +%d, ram page %d\n", part_msg, (int)part_tone, part_undo, ram_page1 ? 1 : 0);

    /* kontrola v RAM: Fill hlásí zápis */
    g_memory.map = saved_map;
    memory_reconnect_ram();
    membrowser_status_clear(0, MB_STATUS_SRC_NONE);
    st->cursor_addr = 0x1200;
    mt_frames(2);
    mt_menu_click("mb.menu_edit", "mb.edit_fill");
    mt_frames(2);
    mt_key(ImGuiKey_Enter, false);
    mt_frames(2);
    m = membrowser_status_get(0, NULL, &tone);
    char ram_msg[256];
    snprintf(ram_msg, sizeof(ram_msg), "%s", m ? m : "");
    const bool ram_zero = (mt_peek(0x1200) == 0x00 && mt_peek(0x120F) == 0x00);
    st->edit_enabled = false;
    membrowser_edited_clear_for_instance(0);
    mt_frames(2);

    TEST_ASSERT_TRUE_MESSAGE(unchanged, "the ROM keeps its bytes (precondition)");
    TEST_ASSERT_NULL_MESSAGE(strstr(fill_msg, "16 bytes written"), "Fill into ROM must not report 16 bytes written");
    TEST_ASSERT_EQUAL_INT_MESSAGE(UI_STATUS_ERROR, fill_tone, "Fill into ROM is reported as an error");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(fill_msg, "read-only"), "the Fill message says the memory is read-only");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, fill_marks, "Fill into ROM marks no byte as edited");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, fill_undo, "Fill into ROM adds no undo level");
    TEST_ASSERT_TRUE(edit_unchanged);
    TEST_ASSERT_EQUAL_INT_MESSAGE(UI_STATUS_ERROR, edit_tone, "typing into ROM is reported as an error");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(edit_msg, "read-only"), "the edit message says the memory is read-only");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, edit_marks, "typing into ROM marks no byte as edited");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, edit_undo, "typing into ROM adds no undo level");
    TEST_ASSERT_TRUE_MESSAGE(edit_stayed, "typing into ROM does not move the cursor");
    TEST_ASSERT_FALSE_MESSAGE(ci_ok, "Char Inserter into ROM reports failure");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, ci_undo, "Char Inserter into ROM adds no undo level");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, ci_marks, "Char Inserter into ROM marks no byte as edited");
    TEST_ASSERT_TRUE_MESSAGE(ci_stayed, "Char Inserter into ROM does not move the cursor");
    TEST_ASSERT_TRUE_MESSAGE(ram_page1, "0x1000 is RAM (precondition)");
    TEST_ASSERT_TRUE_MESSAGE(part_ram, "Fill across ROM and RAM writes the RAM part");
    TEST_ASSERT_EQUAL_INT_MESSAGE(UI_STATUS_WARN, part_tone, "Fill across ROM and RAM is a warning");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(part_msg, "8 of 16 bytes written"), "the warning counts the written bytes");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, part_undo, "Fill across ROM and RAM adds one undo level");
    TEST_ASSERT_TRUE_MESSAGE(ram_zero, "Fill in RAM writes zeros");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(ram_msg, "16 bytes written"), "Fill in RAM reports 16 bytes written");
}

/**
 * @brief 11c: modál Fill: Esc zavře bez zápisu, okno zůstane otevřené a Edit zapnutý.
 *
 * Dřív modál Fill Esc ani Enter neobsluhoval (zjištění 11-0).
 */
static void test_mb_fill_esc(void)
{
    mt_mb_open(REGION_KIND_LOGICAL, 0x2200);
    st_MEMBROWSER_STATE *st = membrowser_window_test_state(0);
    st->edit_enabled = true;
    mt_frames(2);
    const uint8_t before = mt_peek(0x2200);
    mt_menu_click("mb.menu_edit", "mb.edit_fill");
    mt_frames(2);
    TEST_ASSERT_TRUE(mt_popup_named("mb_fill_dialog"));
    mt_key(ImGuiKey_Escape, false);
    mt_frames(2);
    TEST_ASSERT_FALSE_MESSAGE(mt_popup_named("mb_fill_dialog"), "Esc closes the Fill dialog");
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showMemoryBrowserWindow, "Esc in the dialog must not close the window");
    TEST_ASSERT_TRUE_MESSAGE(st->edit_enabled, "Esc in the dialog must not turn Edit off");
    TEST_ASSERT_EQUAL_HEX8(before, mt_peek(0x2200));
    st->edit_enabled = false;
    mt_frames(2);
}

/**
 * @brief 11c: chyby a výsledky souborů ve stavovém řádku instance (místo oken Save error a Load result); Save BIN... přes modál a dialog.
 */
static void test_mb_file_results_in_statusline(void)
{
    mt_mb_open(REGION_KIND_LOGICAL, 0x0100);
    s_gui.showMemoryBrowserWindowExtra[0] = true;
    mt_frames(3);
    ImGuiWindow *w2 = ImGui::FindWindowByName("###mb_2");
    TEST_ASSERT_NOT_NULL(w2);
    membrowser_fileio_test_set_error(1, true, "Cannot open file for writing");
    mt_frames(2);
    TEST_ASSERT_NULL_MESSAGE(ImGui::FindWindowByName("###mb_save_err"), "no Save error window any more");
    en_UI_STATUS tone = UI_STATUS_IDLE;
    TEST_ASSERT_NOT_NULL(membrowser_status_get(1, NULL, &tone));
    TEST_ASSERT_EQUAL_INT(UI_STATUS_ERROR, tone);
    TEST_ASSERT_NULL_MESSAGE(membrowser_status_get(0, NULL, NULL), "the file error of #2 is not in the main window");
    TEST_ASSERT_TRUE(mt_mark_in_window("mb.status_msg1", w2));
    s_gui.showMemoryBrowserWindowExtra[0] = false;
    mt_frames(2);

    /* Save BIN...: modál rozsahu, Enter otevře souborový dialog, Esc ho zavře.
     * Souborový dialog je jedináček IGFD, který si drží ImGuiListClipper
     * s kontextem ImGui, ve kterém poprvé kreslil (dřívější test, kontext už
     * zrušený): test dá dialogu vlastní čerstvou instanci. */
    IGFD::FileDialog *fresh_fd = new IGFD::FileDialog();
    ImGuiFileDialog::Instance(fresh_fd, true);
    mt_menu_click("mb.menu_file", "mb.file_save");
    mt_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(mt_popup_named("mb_save_range"), "Save BIN... opens the range dialog");
    TEST_ASSERT_TRUE(mt_mark_exists("mb.save_ok"));
    mt_key(ImGuiKey_Enter, false);
    mt_frames(3);
    TEST_ASSERT_FALSE(mt_popup_named("mb_save_range"));
    TEST_ASSERT_TRUE_MESSAGE(ImGuiFileDialog::Instance()->IsOpened("MembrowserSaveFch"), "Enter in the range dialog opens the file dialog");
    mt_key(ImGuiKey_Escape, false);
    mt_frames(3);
    TEST_ASSERT_FALSE_MESSAGE(ImGuiFileDialog::Instance()->IsOpened("MembrowserSaveFch"), "Esc closes the file dialog");
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showMemoryBrowserWindow, "Esc in the file dialog must not close the window");
    if (ImGuiFileDialog::Instance()->IsOpened()) ImGuiFileDialog::Instance()->Close();
    mt_frames(2);
    ImGuiFileDialog::Instance(nullptr, true);
    delete fresh_fd;
}

/** @brief Soubor pro test Load BIN (S5 Z5 V2). */
#define MT_LOAD_FILE "test_d11_load.bin"

/**
 * @brief Klikne do pole File Name otevřeného souborového dialogu (horní modál) a napíše jméno.
 *
 * IGFD prvky neznačí ui_test_mark(): pole leží v patičce dialogu, proto
 * test kliká uprostřed šířky dialogu od spodního okraje nahoru, dokud klik
 * neaktivuje textové pole, které mění jméno souboru dialogu.
 *
 * @param name Jméno souboru (ASCII).
 */
static void mt_file_dialog_type_name(const char *name)
{
    ImGuiWindow *dlg = ImGui::GetTopMostPopupModal();
    TEST_ASSERT_NOT_NULL_MESSAGE(dlg, "the file dialog is the top modal");
    const float x = dlg->Pos.x + dlg->Size.x * 0.4f;
    bool found = false;
    for (float y = dlg->Pos.y + dlg->Size.y - 4.0f; y > dlg->Pos.y + dlg->Size.y * 0.6f; y -= 4.0f) {
        ImGuiIO &io = ImGui::GetIO();
        io.AddMousePosEvent(x, y);
        mt_frame();
        io.AddMouseButtonEvent(0, true);
        mt_frame();
        io.AddMouseButtonEvent(0, false);
        mt_frame();
        const ImGuiID act = ImGui::GetActiveID();
        if (act != 0 && ImGui::GetInputTextState(act) != NULL) {
            io.AddInputCharacter('Q');
            mt_frame();
            const std::string cur = ImGuiFileDialog::Instance()->GetCurrentFileName(IGFD_ResultMode_KeepInputFile);
            if (cur.find('Q') != std::string::npos) {
                found = true;
                break;
            }
        }
    }
    TEST_ASSERT_TRUE_MESSAGE(found, "the File Name field of the file dialog was not found");
    /* Q smazat a napsat jméno */
    mt_key(ImGuiKey_Backspace, false);
    for (const char *c = name; *c; c++) ImGui::GetIO().AddInputCharacter((unsigned)*c);
    mt_frame();
    TEST_ASSERT_EQUAL_STRING(name, ImGuiFileDialog::Instance()->GetCurrentFileName(IGFD_ResultMode_KeepInputFile).c_str());
}

/**
 * @brief S5 Z5 V2: Enter, který potvrdí souborový dialog Load, nesmí potvrdit i modál Load BIN Range.
 *
 * Zkouška myší po 11c (smoke-c 19): po Enter v poli File Name se paměť
 * načetla rovnou ("Loaded 65536 bytes ..."), modál rozsahu se neukázal.
 * Dialog vrátí OK ve snímku stisku Enter, modál se otevře v témže snímku
 * a jeho tlačítko Load (Enter = hlavní tlačítko patičky) vzalo stejný Enter.
 */
static void test_mb_load_enter_keeps_range_modal(void)
{
    FILE *f = fopen(MT_LOAD_FILE, "wb");
    TEST_ASSERT_NOT_NULL(f);
    for (int i = 0; i < 16; i++) fputc(0xA5, f);
    fclose(f);

    mt_mb_open(REGION_KIND_LOGICAL, 0x0100);
    membrowser_status_clear(0, MB_STATUS_SRC_NONE);
    mt_menu_click("mb.menu_file", "mb.file_load");
    mt_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(ImGuiFileDialog::Instance()->IsOpened("MembrowserLoadFch"), "Load BIN... opens the file dialog");
    mt_file_dialog_type_name(MT_LOAD_FILE);
    mt_key(ImGuiKey_Enter, false);
    mt_frames(3);
    const char *msg = membrowser_status_get(0, NULL, NULL);
    const bool loaded = msg && strstr(msg, "Loaded");
    const bool modal = mt_popup_named("mb_load_range");
    /* Esc zavře modál rozsahu a nic se nenačte */
    if (modal) {
        mt_key(ImGuiKey_Escape, false);
        mt_frames(2);
    }
    const char *msg2 = membrowser_status_get(0, NULL, NULL);
    const bool loaded_after_esc = msg2 && strstr(msg2, "Loaded");
    const bool modal_after_esc = mt_popup_named("mb_load_range");
    if (ImGuiFileDialog::Instance()->IsOpened()) ImGuiFileDialog::Instance()->Close();
    mt_frames(2);
    remove(MT_LOAD_FILE);

    TEST_ASSERT_FALSE_MESSAGE(loaded, "Enter in the file dialog must not load without the range dialog");
    TEST_ASSERT_TRUE_MESSAGE(modal, "Enter in the file dialog opens the Load BIN Range dialog");
    TEST_ASSERT_FALSE_MESSAGE(modal_after_esc, "Esc closes the Load BIN Range dialog");
    TEST_ASSERT_FALSE_MESSAGE(loaded_after_esc, "Esc in the Load BIN Range dialog loads nothing");
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showMemoryBrowserWindow, "Esc in the range dialog keeps the window open");
}

/** @brief Existující soubor pro test dotazu na přepsání (S6 Z1, Z2). */
#define MT_OVERWRITE_FILE "test_d11_overwrite.bin"

/**
 * @brief Okno ImGui kreslené v minulém snímku, jehož jméno končí daným textem.
 * @param suffix Konec jména ("##MembrowserSaveFch").
 * @return Okno, nebo NULL.
 */
static ImGuiWindow *mt_window_ending(const char *suffix)
{
    const size_t sl = strlen(suffix);
    for (ImGuiWindow *w : GImGui->Windows) {
        const size_t nl = strlen(w->Name);
        if (w->WasActive && nl >= sl && strcmp(w->Name + nl - sl, suffix) == 0) return w;
    }
    return NULL;
}

/**
 * @brief Vzdálenost středů dvou oken v px.
 * @param a Okno.
 * @param b Okno.
 * @return Větší z vodorovné a svislé vzdálenosti středů.
 */
static float mt_center_dist(const ImGuiWindow *a, const ImGuiWindow *b)
{
    const float dx = fabsf((a->Pos.x + a->Size.x * 0.5f) - (b->Pos.x + b->Size.x * 0.5f));
    const float dy = fabsf((a->Pos.y + a->Size.y * 0.5f) - (b->Pos.y + b->Size.y * 0.5f));
    return dx > dy ? dx : dy;
}

/**
 * @brief Leží okno nad oknem hostitele (ve stejném okně systému, nebo v okně systému, jehož rodičem je okno hostitele)?
 *
 * Rodič okna systému (ParentViewportId) z okna systému dělá podřízené okno
 * rodiče: backend SDL3 ho nastaví přes SDL_SetWindowParent(), takže leží
 * nad ním `[neověřeno pro všechny systémy]`.
 *
 * @param w    Okno.
 * @param host Hostitel.
 * @return true = ano.
 */
static bool mt_vp_over(const ImGuiWindow *w, const ImGuiWindow *host)
{
    if (!w->Viewport || !host->Viewport) return false;
    return w->Viewport == host->Viewport || w->Viewport->ParentViewportId == host->Viewport->ID;
}

/**
 * @brief S6 Z1 a Z2: dotaz na přepsání leží nad souborovým dialogem a další dialog se otevře nad oknem nástroje.
 *
 * Zkouška myší po S5 (V4, shots-d11c-s5-loadsave/14): po potvrzení jména
 * existujícího souboru zůstal dialog ztmavený a dotaz "The selected file
 * already exists!" nebyl na ploše vidět, ukázal se až po vzetí okna
 * nástroje do popředí. Dialog se pro dotaz přepnul z modálu na běžné okno
 * (vlastní okno systému, rodič hlavní okno) a dotaz dostal další okno
 * systému s rodičem oknem nástroje, tedy pod oknem dialogu. V5
 * (loadsave/25): po Esc z dotazu se Load BIN... otevřel nad hlavním oknem:
 * příznak čekajícího dotazu (okResultToConfirm) zůstal nastavený a další
 * dialog se kreslil jako běžné okno v hlavním okně systému.
 */
static void test_mb_overwrite_question_over_dialog(void)
{
    mt_viewports_enable();
    FILE *f = fopen(MT_OVERWRITE_FILE, "wb");
    TEST_ASSERT_NOT_NULL(f);
    fputc(0x5A, f);
    fclose(f);
    IGFD::FileDialog *fresh_fd = new IGFD::FileDialog();
    ImGuiFileDialog::Instance(fresh_fd, true);

    mt_mb_open(REGION_KIND_LOGICAL, 0x0100);
    ImGuiWindow *mb = ImGui::FindWindowByName("###mb_main");
    TEST_ASSERT_NOT_NULL(mb);
    TEST_ASSERT_TRUE_MESSAGE(mb->Viewport != ImGui::GetMainViewport(), "the Memory Browser has its own viewport");

    mt_menu_click("mb.menu_file", "mb.file_save");
    mt_frames(2);
    TEST_ASSERT_TRUE(mt_popup_named("mb_save_range"));
    mt_key(ImGuiKey_Enter, false);
    mt_frames(3);
    TEST_ASSERT_TRUE(ImGuiFileDialog::Instance()->IsOpened("MembrowserSaveFch"));
    ImGuiWindow *dlg = mt_window_ending("##MembrowserSaveFch");
    TEST_ASSERT_NOT_NULL(dlg);
    /* od S19 je dialog (686 px) širší než okno ve výchozí šířce (640 px): má vlastní okno systému s rodičem oknem nástroje */
    TEST_ASSERT_TRUE_MESSAGE(mt_vp_over(dlg, mb), "the file dialog lies over the window of the Memory Browser");

    mt_file_dialog_type_name(MT_OVERWRITE_FILE);
    mt_key(ImGuiKey_Enter, false);
    mt_frames(4);
    ImGuiWindow *q = mt_window_ending("MembrowserSaveFchOverWriteDialog");
    dlg = mt_window_ending("##MembrowserSaveFch");
    TEST_ASSERT_NOT_NULL_MESSAGE(q, "Enter on an existing file asks before overwriting");
    TEST_ASSERT_NOT_NULL_MESSAGE(dlg, "the file dialog stays open under the question");
    const bool same_vp = (q->Viewport == dlg->Viewport);
    const bool dlg_in_mb = mt_vp_over(dlg, mb);
    const bool q_top = (ImGui::GetTopMostPopupModal() == q);
    /* IGFD středí dotaz na obsah dialogu (bez titulku) */
    const ImVec2 dc = dlg->ContentRegionRect.GetCenter();
    const float q_dx = fabsf(q->Pos.x + q->Size.x * 0.5f - dc.x);
    const float q_dy = fabsf(q->Pos.y + q->Size.y * 0.5f - dc.y);
    const float q_dist = q_dx > q_dy ? q_dx : q_dy;
    printf("overwrite: question vp %08X, dialog vp %08X, mb vp %08X, dialog modal %d, center dist %.1f px\n", q->Viewport ? q->Viewport->ID : 0,
           dlg->Viewport ? dlg->Viewport->ID : 0, mb->Viewport->ID, (dlg->Flags & ImGuiWindowFlags_Modal) ? 1 : 0, q_dist);
    printf("overwrite: question %.0f,%.0f %.0fx%.0f; dialog %.0f,%.0f %.0fx%.0f; mb vp %.0f,%.0f %.0fx%.0f\n", q->Pos.x, q->Pos.y, q->Size.x, q->Size.y,
           dlg->Pos.x, dlg->Pos.y, dlg->Size.x, dlg->Size.y, mb->Viewport->Pos.x, mb->Viewport->Pos.y, mb->Viewport->Size.x, mb->Viewport->Size.y);

    /* S17 bod 4: Esc zavře jen dotaz, dialog zůstane otevřený se zadaným jménem (dřív Esc zavřel i dialog a celé
     * uložení zrušil); druhé Enter se ptá znovu; držený Esc (opakování klávesy) dialog nezavře */
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    mt_frames(3);
    const bool esc_q_gone = mt_window_ending("MembrowserSaveFchOverWriteDialog") == NULL;
    const bool esc_dlg_open = ImGuiFileDialog::Instance()->IsOpened("MembrowserSaveFch") && mt_window_ending("##MembrowserSaveFch") != NULL;
    const bool esc_dlg_top = (ImGui::GetTopMostPopupModal() == mt_window_ending("##MembrowserSaveFch"));
    const std::string esc_name = ImGuiFileDialog::Instance()->GetCurrentFileName(IGFD_ResultMode_KeepInputFile);
    /* klávesa držená přes prodlevu opakování (ImGuiIO::KeyRepeatDelay) */
    for (int i = 0; i < 60; i++) mt_frame();
    const bool esc_held_open = ImGuiFileDialog::Instance()->IsOpened("MembrowserSaveFch");
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
    mt_frames(2);
    printf("esc in question: question gone %d, dialog open %d, dialog top modal %d, name '%s', open while Esc held %d\n", esc_q_gone ? 1 : 0,
           esc_dlg_open ? 1 : 0, esc_dlg_top ? 1 : 0, esc_name.c_str(), esc_held_open ? 1 : 0);
    struct stat sb;
    const bool kept_after_q_esc = (stat(MT_OVERWRITE_FILE, &sb) == 0 && sb.st_size == 1);
    /* dialog zůstal: OK (Enter v poli jména) se ptá znovu */
    bool asks_again = false;
    if (esc_dlg_open) {
        mt_file_dialog_type_name(MT_OVERWRITE_FILE);
        mt_key(ImGuiKey_Enter, false);
        mt_frames(4);
        asks_again = mt_window_ending("MembrowserSaveFchOverWriteDialog") != NULL;
        /* dotaz zavřít a potom Esc v dialogu: ten zavře dialog */
        mt_key(ImGuiKey_Escape, false);
        mt_frames(3);
        mt_key(ImGuiKey_Escape, false);
        mt_frames(3);
    }
    const bool closed = !ImGuiFileDialog::Instance()->IsOpened();
    if (!closed) ImGuiFileDialog::Instance()->Close();
    mt_frames(2);
    const bool kept = (stat(MT_OVERWRITE_FILE, &sb) == 0 && sb.st_size == 1);
    mt_menu_click("mb.menu_file", "mb.file_load");
    mt_frames(3);
    ImGuiWindow *ld = mt_window_ending("##MembrowserLoadFch");
    const bool ld_modal = ld && (ld->Flags & ImGuiWindowFlags_Modal);
    const bool ld_in_mb = ld && mt_vp_over(ld, mb);
    const float ld_dist = ld ? mt_center_dist(ld, mb) : 1e9f;
    printf("load after esc: modal %d, vp %08X, center dist to mb %.1f px\n", ld_modal ? 1 : 0, (ld && ld->Viewport) ? ld->Viewport->ID : 0, ld_dist);
    if (ImGuiFileDialog::Instance()->IsOpened()) ImGuiFileDialog::Instance()->Close();
    mt_frames(2);

    /* další Save BIN...: dialog se po otevření neptá (dotaz z minula nezůstal čekat) */
    mt_menu_click("mb.menu_file", "mb.file_save");
    mt_frames(2);
    mt_key(ImGuiKey_Enter, false);
    mt_frames(3);
    const bool save_again = ImGuiFileDialog::Instance()->IsOpened("MembrowserSaveFch");
    const bool stale_q = mt_window_ending("MembrowserSaveFchOverWriteDialog") != NULL;
    if (ImGuiFileDialog::Instance()->IsOpened()) ImGuiFileDialog::Instance()->Close();
    mt_frames(2);
    remove(MT_OVERWRITE_FILE);
    ImGuiFileDialog::Instance(nullptr, true);
    delete fresh_fd;

    TEST_ASSERT_TRUE_MESSAGE(same_vp, "the overwrite question lies in the same window as the file dialog");
    TEST_ASSERT_TRUE_MESSAGE(dlg_in_mb, "the file dialog stays over the Memory Browser while asking");
    TEST_ASSERT_TRUE_MESSAGE(q_top, "the overwrite question is the top modal");
    TEST_ASSERT_TRUE_MESSAGE(q_dist < 2.0f, "the overwrite question is centred on the file dialog");
    TEST_ASSERT_TRUE_MESSAGE(esc_q_gone, "Esc in the question closes the question");
    TEST_ASSERT_TRUE_MESSAGE(esc_dlg_open, "Esc in the question keeps the file dialog open");
    TEST_ASSERT_TRUE_MESSAGE(esc_dlg_top, "after Esc in the question the file dialog is the top modal again");
    TEST_ASSERT_EQUAL_STRING_MESSAGE(MT_OVERWRITE_FILE, esc_name.c_str(), "Esc in the question keeps the file name");
    TEST_ASSERT_TRUE_MESSAGE(esc_held_open, "Esc held down in the question does not close the file dialog");
    TEST_ASSERT_TRUE_MESSAGE(kept_after_q_esc, "Esc in the question does not overwrite the file");
    TEST_ASSERT_TRUE_MESSAGE(asks_again, "OK after Esc in the question asks again");
    TEST_ASSERT_TRUE_MESSAGE(closed, "Esc in the file dialog (no question open) closes the dialog");
    TEST_ASSERT_TRUE_MESSAGE(kept, "closing the dialog does not overwrite the file");
    TEST_ASSERT_NOT_NULL_MESSAGE(ld, "Load BIN... opens the file dialog after Esc");
    TEST_ASSERT_TRUE_MESSAGE(ld_modal, "the next file dialog is modal again");
    TEST_ASSERT_TRUE_MESSAGE(ld_in_mb, "the next file dialog lies over the Memory Browser");
    TEST_ASSERT_TRUE_MESSAGE(ld_dist < 2.0f, "the next file dialog is centred on the Memory Browser");
    TEST_ASSERT_TRUE_MESSAGE(save_again, "Save BIN... opens the file dialog again");
    TEST_ASSERT_FALSE_MESSAGE(stale_q, "a new file dialog does not ask about overwriting before OK");
}

/**
 * @brief S6 Z2: souborový dialog okna nástroje se otevře uprostřed okna, které ho otevřelo, i po přesunu okna.
 *
 * Bez oken systému leží okno nástroje v hlavním viewportu. Modál IGFD se
 * dřív středil na střed viewportu okna (tady hlavního okna), a to jen při
 * prvním otevření (ImGuiCond_FirstUseEver), takže po přesunu okna nástroje
 * se otevíral na staré poloze.
 */
static void test_mb_file_dialog_centred_on_window(void)
{
    IGFD::FileDialog *fresh_fd = new IGFD::FileDialog();
    ImGuiFileDialog::Instance(fresh_fd, true);
    /* okno dál od rohu plochy: dialog (686 px) je od S19 širší než okno ve výchozí šířce (640 px) a u okraje plochy
     * by ho místo středu okna určovala hranice pracovní plochy */
    s_mb_main_pos = ImVec2(300.0f, 200.0f);
    mt_mb_open(REGION_KIND_LOGICAL, 0x0100);
    ImGuiWindow *mb = ImGui::FindWindowByName("###mb_main");
    TEST_ASSERT_NOT_NULL(mb);
    float dist[2] = { 1e9f, 1e9f };
    for (int pass = 0; pass < 2; pass++) {
        /* druhé otevření po přesunu okna */
        if (pass == 1) {
            s_mb_main_pos = ImVec2(900.0f, 700.0f);
            mt_frames(2);
        }
        mt_menu_click("mb.menu_file", "mb.file_save");
        mt_frames(2);
        mt_key(ImGuiKey_Enter, false);
        mt_frames(3);
        ImGuiWindow *dlg = mt_window_ending("##MembrowserSaveFch");
        if (dlg) dist[pass] = mt_center_dist(dlg, mb);
        printf("file dialog pass %d: dialog %.0f,%.0f %.0fx%.0f; window %.0f,%.0f %.0fx%.0f\n", pass, dlg ? dlg->Pos.x : 0.0f, dlg ? dlg->Pos.y : 0.0f,
               dlg ? dlg->Size.x : 0.0f, dlg ? dlg->Size.y : 0.0f, mb->Pos.x, mb->Pos.y, mb->Size.x, mb->Size.y);
        mt_key(ImGuiKey_Escape, false);
        mt_frames(3);
        if (ImGuiFileDialog::Instance()->IsOpened()) ImGuiFileDialog::Instance()->Close();
        mt_frames(2);
    }
    ImGuiFileDialog::Instance(nullptr, true);
    delete fresh_fd;
    TEST_ASSERT_TRUE_MESSAGE(dist[0] < 2.0f, "the file dialog opens centred on the Memory Browser");
    TEST_ASSERT_TRUE_MESSAGE(dist[1] < 2.0f, "the file dialog follows the Memory Browser after a move");
}

/**
 * @brief 11c: modál poznámky: Delete zakázané u nové poznámky, Save uloží, Edit > Delete Annotation smaže.
 *
 * Dřív Delete aktivní i u nové poznámky a v hlavičce interní čísla
 * "Region kind: %d Sub-ID: %d" (V180).
 */
static void test_mb_annotation_dialog(void)
{
    mt_mb_open(REGION_KIND_LOGICAL, 0x2300);
    membrowser_annotations_remove(REGION_KIND_LOGICAL, 0, 0x2300);
    mt_menu_click("mb.menu_edit", "mb.edit_annot");
    mt_frames(2);
    TEST_ASSERT_TRUE_MESSAGE(mt_popup_named("mb_annot_dialog"), "Add Annotation... opens the annotation dialog");
    mt_click_mark("mb.annot_delete");
    TEST_ASSERT_TRUE_MESSAGE(mt_popup_named("mb_annot_dialog"), "Delete is disabled for a new annotation");
    mt_click_mark("mb.annot_text");
    ImGui::GetIO().AddInputCharactersUTF8("note");
    mt_frames(2);
    mt_click_mark("mb.annot_save");
    mt_frames(2);
    TEST_ASSERT_FALSE(mt_popup_named("mb_annot_dialog"));
    const st_MB_ANNOTATION *a = membrowser_annotations_find(REGION_KIND_LOGICAL, 0, 0x2300);
    TEST_ASSERT_NOT_NULL_MESSAGE(a, "Save stores the annotation");
    TEST_ASSERT_EQUAL_STRING("note", a->text);
    mt_menu_click("mb.menu_edit", "mb.edit_annot_del");
    TEST_ASSERT_NULL_MESSAGE(membrowser_annotations_find(REGION_KIND_LOGICAL, 0, 0x2300), "Edit > Delete Annotation removes it");
}

/**
 * @brief 11c: Esc postupně zavře hledání, vypne Edit, pak zavře okno; nikdy pod nabídkou.
 *
 * Dřív Esc obsluhovala dvě místa ve stejném snímku: jedno Esc zavřelo
 * panel hledání a zároveň vypnulo Edit, okno Esc nezavřelo nikdy (V202).
 */
static void test_mb_esc_order(void)
{
    mt_mb_open(REGION_KIND_LOGICAL, 0x0100);
    st_MEMBROWSER_STATE *st = membrowser_window_test_state(0);
    mt_click_mark("mb.hex_cursor");
    st->edit_enabled = true;
    st->search_panel_open = true;
    mt_frames(2);
    ImGui::FocusWindow(ImGui::FindWindowByName("###mb_main"));
    mt_frames(1);

    /* otevřená nabídka: Esc zavře jen ji */
    mt_click_mark("mb.menu_view");
    TEST_ASSERT_TRUE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
    mt_key(ImGuiKey_Escape, false);
    TEST_ASSERT_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId));
    TEST_ASSERT_TRUE_MESSAGE(st->search_panel_open, "Esc that closed the menu must not close the search");
    TEST_ASSERT_TRUE(st->edit_enabled);
    TEST_ASSERT_TRUE(s_gui.showMemoryBrowserWindow);

    mt_key(ImGuiKey_Escape, false);
    TEST_ASSERT_FALSE_MESSAGE(st->search_panel_open, "the first Esc closes the search panel");
    TEST_ASSERT_TRUE_MESSAGE(st->edit_enabled, "the first Esc must not also turn Edit off");
    mt_key(ImGuiKey_Escape, false);
    TEST_ASSERT_FALSE_MESSAGE(st->edit_enabled, "the second Esc turns Edit off");
    TEST_ASSERT_TRUE(s_gui.showMemoryBrowserWindow);
    mt_key(ImGuiKey_Escape, false);
    TEST_ASSERT_FALSE_MESSAGE(s_gui.showMemoryBrowserWindow, "the third Esc closes the window");
}

/**
 * @brief 11c: žádosti prohlídky oken (membrowser_window_test_request()) otevřou panely s výsledky a modály instance.
 */
static void test_mb_tour_requests(void)
{
    mt_mb_open(REGION_KIND_LOGICAL, 0x1200);
    st_MEMBROWSER_STATE *st = membrowser_window_test_state(0);
    membrowser_window_test_request(0, MB_TEST_REQ_PANELS);
    mt_frames(3);
    TEST_ASSERT_TRUE(st->regions_panel_open && st->layers_panel_open && st->search_panel_open);
    TEST_ASSERT_EQUAL_INT(12, st->search_results_count);
    TEST_ASSERT_TRUE(membrowser_window_test_result_rows() > 0);
    const en_MB_TEST_REQUEST modals[3] = { MB_TEST_REQ_FILL, MB_TEST_REQ_SAVE, MB_TEST_REQ_ANNOT };
    const char *const names[3] = { "mb_fill_dialog", "mb_save_range", "mb_annot_dialog" };
    for (int i = 0; i < 3; i++) {
        membrowser_window_test_request(0, modals[i]);
        mt_frames(3);
        TEST_ASSERT_TRUE_MESSAGE(mt_popup_named(names[i]), names[i]);
        mt_key(ImGuiKey_Escape, false);
        mt_frames(2);
        TEST_ASSERT_FALSE(mt_popup_named(names[i]));
    }
    membrowser_window_test_request(0, MB_TEST_REQ_RESET);
    mt_frames(2);
    TEST_ASSERT_FALSE(st->search_panel_open || st->regions_panel_open || st->layers_panel_open || st->edit_enabled);
}

/**
 * @brief Vypíše střed značky v souřadnicích okna (pro skript zkoušky myší tools/smoke_d11c.ps1).
 * @param mark Jméno značky.
 * @param w    Okno, ke kterému se souřadnice vztahují.
 */
static void mt_print_mark(const char *mark, const ImGuiWindow *w)
{
    const ImVec4 r = ui_test_rect(mark);
    if (r.z <= r.x) {
        printf("MARK %-24s (none)\n", mark);
        return;
    }
    printf("MARK %-24s %d,%d\n", mark, (int)((r.x + r.z) * 0.5f - w->Pos.x), (int)((r.y + r.w) * 0.5f - w->Pos.y));
}

/* ================================================================
 * Memory Browser: ovládání stránek a panelů v řádku nabídky (krok S19)
 * ================================================================ */

/** @brief Dvojice složek měřítka UI, ve kterých se ověřuje rozvržení S19 (jako testy uikit). */
static const struct {
    float monitor; /**< měřítko monitoru */
    int percent;   /**< ruční měřítko v procentech */
} k_s19_scales[] = {{1.0f, 100}, {1.75f, 100}, {1.0f, 75}, {1.75f, 150}};

/** @brief Počet položek k_s19_scales. */
#define MT_S19_SCALES ((int)(sizeof(k_s19_scales) / sizeof(k_s19_scales[0])))

/**
 * @brief Nejmenší šířka okna Memory Browser před krokem S19 v logických px, při které se vešla celá lišta nástrojů.
 *
 * Změřeno tímto testem na stavu 48e827b1 při měřítku 1,0 (anglicky, region
 * Logical Z80): levá část lišty končila na 592 px, pravá skupina (šipky,
 * Page N of M, Regions, Layers) byla široká 357 px, mezi nimi 16 px
 * a vpravo okraj 8 px. Tehdejší konstanta MB_WIN_MIN_W byla 600: okno šlo
 * zúžit i pod tuto šířku, pravá skupina lišty pak ale ležela mimo okno
 * a řádek výpisu (609 px a okraje) byl oříznutý.
 */
#define MT_S19_OLD_FIT_W 973.0f
/** @brief Konstanta MB_WIN_MIN_W před krokem S19 v logických px (okno s oříznutým obsahem, viz MT_S19_OLD_FIT_W). */
#define MT_S19_OLD_MIN_W 600.0f

/**
 * @brief Zavře okna, zruší kontext ImGui a vytvoří nový v daném měřítku UI.
 *
 * Nový kontext nemá uložené velikosti oken, takže se Memory Browser otevře
 * ve výchozí velikosti daného měřítka.
 *
 * @param index Index do k_s19_scales.
 * @post Měřítko platí do setUp() dalšího testu (ten vrací 1,0 a 100 %).
 */
static void mt_s19_restart(int index)
{
    s_gui.showMemoryBrowserWindow = false;
    s_gui.showMemoryHeatmapWindow = false;
    mt_frames(2);
    mt_context_destroy(s_ctx);
    ui_scale_set_monitor(k_s19_scales[index].monitor);
    ui_scale_set_user_percent(k_s19_scales[index].percent);
    s_ctx = mt_context_create();
}

/**
 * @brief S19: šipky stránek, text stránky a přepínače Regions a Layers jsou v řádku nabídky vpravo; lišta končí Search.
 *
 * Řádek nabídky je stejně vysoký jako v okně bez těchto prvků (Memory
 * Heatmap). Stránkování a přepínače fungují z nové polohy. Čtyři měřítka.
 */
static void test_s19_menubar_controls(void)
{
    for (int s = 0; s < MT_S19_SCALES; s++) {
        mt_s19_restart(s);
        char msg[96];
        snprintf(msg, sizeof(msg), "scale %.3f", ui_scale_get());
        mt_mb_open(REGION_KIND_LOGICAL, 0x0300);
        mt_frames(3);
        ImGuiWindow *w = ImGui::FindWindowByName("###mb_main");
        TEST_ASSERT_NOT_NULL(w);
        const ImRect bar = w->MenuBarRect();
        const float right = w->Pos.x + w->Size.x - w->WindowPadding.x;

        /* v řádku nabídky, za nabídkami, v pořadí a bez překryvu; poslední končí na pravém okraji obsahu */
        const char *const grp[] = { "mb.page_prev", "mb.page_next", "mb.page_text", "mb.regions_toggle", "mb.layers_toggle" };
        float x = ui_test_rect("mb.menu_view").z;
        for (const char *m : grp) {
            TEST_ASSERT_TRUE_MESSAGE(mt_mark_exists(m), m);
            const ImVec4 r = ui_test_rect(m);
            TEST_ASSERT_TRUE_MESSAGE(r.y >= bar.Min.y && r.w <= bar.Max.y, m);
            TEST_ASSERT_TRUE_MESSAGE(r.x >= x, m);
            x = r.z;
        }
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, right, ui_test_rect("mb.layers_toggle").z, msg);
        int level = -1;
        ui_table_tool_test_menubar_right(&level);
        TEST_ASSERT_EQUAL_INT_MESSAGE(UI_MENUBAR_LEVEL_FULL, level, msg);

        /* řádek nabídky není vyšší než v okně bez těchto prvků */
        s_gui.showMemoryHeatmapWindow = true;
        mt_frames(3);
        ImGuiWindow *hm = ImGui::FindWindowByName(MT_HM_WIN);
        TEST_ASSERT_NOT_NULL(hm);
        TEST_ASSERT_TRUE_MESSAGE(hm->MenuBarHeight > 0.0f, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.01f, hm->MenuBarHeight, w->MenuBarHeight, msg);
        s_gui.showMemoryHeatmapWindow = false;
        ImGui::FocusWindow(w);
        mt_frames(3);

        /* lišta: poslední prvek je Search, pod řádkem nabídky */
        const ImVec4 search = ui_test_rect("mb.search_btn");
        TEST_ASSERT_TRUE_MESSAGE(search.y >= bar.Max.y, msg);
        const char *const tb[] = { "mb.region_combo", "mb.goto", "mb.goto_go", "mb.edit_toggle" };
        for (const char *m : tb) TEST_ASSERT_TRUE_MESSAGE(ui_test_rect(m).z <= search.x, m);
        for (const char *m : grp) TEST_ASSERT_TRUE_MESSAGE(ui_test_rect(m).w <= search.y, m);

        /* stránkování a přepínače z nové polohy */
        st_MEMBROWSER_STATE *st = membrowser_window_test_state(0);
        mt_click_mark("mb.page_next");
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(0x0400, mt_cursor(0), msg);
        mt_click_mark("mb.page_prev");
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(0x0300, mt_cursor(0), msg);
        /* okno se po otevření panelu samo rozšíří a prvky vpravo se posunou: před dalším klikem nechat ustálit */
        mt_click_mark("mb.regions_toggle");
        TEST_ASSERT_TRUE_MESSAGE(st->regions_panel_open, msg);
        mt_frames(6);
        mt_click_mark("mb.layers_toggle");
        TEST_ASSERT_TRUE_MESSAGE(st->layers_panel_open, msg);
        mt_frames(6);
        mt_click_mark("mb.layers_toggle");
        TEST_ASSERT_FALSE_MESSAGE(st->layers_panel_open, msg);
        /* od S20 se okno po zavření panelu vrátí na šířku před růstem: nechat ustálit */
        mt_frames(6);
        mt_click_mark("mb.regions_toggle");
        TEST_ASSERT_FALSE_MESSAGE(st->regions_panel_open, msg);
    }
}

/**
 * @brief S19: nejmenší šířku okna určuje výpis (16 bajtů, ASCII, posuvník) a levá část lišty, ne plná lišta jako dřív.
 *
 * Okno zmenšené pod minimum zůstane na minimu: vejde se celý řádek výpisu,
 * lišta po Search, pravá skupina řádku nabídky vedle nabídek (bez překryvu
 * a bez přesahu) a nezkrácený stavový řádek s režimem "MZ-700" nebo
 * "MZ-800" bez přípony "mode". Minimum je menší než šířka, kterou dřív
 * potřebovala celá lišta (MT_S19_OLD_FIT_W); proti dřívější konstantě
 * 600 px, při které byl obsah oříznutý, menší není. Přepnutí na 32 bajtů
 * na řádek a zpět okno neroztáhne. Větší šířka zůstane, jak ji uživatel
 * nastavil. Otevřený panel Regions nebo Layers a panel hledání okno na
 * minimu rozšíří (výpis vedle panelů celý, tlačítka hledání v okně);
 * zavření ho vrátí na minimum (od S20, dřív zůstávalo široké). Čtyři
 * měřítka; šířky vypíše.
 */
static void test_s19_min_width(void)
{
    for (int s = 0; s < MT_S19_SCALES; s++) {
        mt_s19_restart(s);
        char msg[128];
        mt_mb_open(REGION_KIND_LOGICAL, 0x0300);
        mt_frames(3);
        ImGuiWindow *w = ImGui::FindWindowByName("###mb_main");
        TEST_ASSERT_NOT_NULL(w);
        const float def_w = w->Size.x;
        ImGui::SetWindowSize("###mb_main", ImVec2(40.0f, ui_px(480.0f)));
        mt_frames(4);
        const float min_w = w->Size.x;
        const float right = w->Pos.x + w->Size.x - w->WindowPadding.x;
        st_MEMBROWSER_STATE *st = membrowser_window_test_state(0);
        int level = -1;
        const ImVec4 grp = ui_table_tool_test_menubar_right(&level);
        printf("S19 scale %.3f: default width %.0f px, minimum width %.0f px (before S19: constant %.0f px, whole toolbar %.0f px), "
               "hex row %.0f px, toolbar ends %.0f px, menu bar level %d\n",
               ui_scale_get(), def_w, min_w, ui_px(MT_S19_OLD_MIN_W), ui_px(MT_S19_OLD_FIT_W), st->hex_content_w,
               ui_test_rect("mb.search_btn").z - w->Pos.x, level);
        snprintf(msg, sizeof(msg), "scale %.3f minimum width %.0f", ui_scale_get(), min_w);
        /* menší než šířka, kterou dřív potřebovala celá lišta */
        TEST_ASSERT_TRUE_MESSAGE(min_w < ui_px(MT_S19_OLD_FIT_W) * 0.75f, msg);
        TEST_ASSERT_TRUE_MESSAGE(def_w >= min_w, msg);
        TEST_ASSERT_FALSE_MESSAGE(w->ScrollbarX, msg);
        TEST_ASSERT_FALSE_MESSAGE(w->ScrollbarY, msg);

        /* celý řádek výpisu: 16 bajtů, sloupec ASCII a posuvník */
        TEST_ASSERT_TRUE_MESSAGE(st->hex_content_w > 0.0f, msg);
        TEST_ASSERT_TRUE_MESSAGE(w->Size.x - 2.0f * w->WindowPadding.x >= st->hex_content_w - 0.5f, msg);
        ImGuiWindow *hex = mt_hex_table_window("mb_main");
        TEST_ASSERT_NOT_NULL(hex);
        TEST_ASSERT_TRUE_MESSAGE(hex->Size.x >= st->hex_content_w - 0.5f, msg);

        /* lišta po Search */
        TEST_ASSERT_TRUE_MESSAGE(ui_test_rect("mb.search_btn").z <= right + 0.5f, msg);

        /* pravá skupina řádku nabídky: vedle nabídek, bez překryvu, bez přesahu */
        TEST_ASSERT_TRUE_MESSAGE(level >= UI_MENUBAR_LEVEL_FULL, msg);
        TEST_ASSERT_TRUE_MESSAGE(grp.x >= ui_test_rect("mb.menu_view").z, msg);
        TEST_ASSERT_TRUE_MESSAGE(grp.z <= right + 0.5f, msg);
        TEST_ASSERT_TRUE_MESSAGE(ui_test_rect("mb.page_prev").x >= ui_test_rect("mb.menu_view").z, msg);
        TEST_ASSERT_TRUE_MESSAGE(ui_test_rect("mb.layers_toggle").z <= right + 0.5f, msg);

        /* stavový řádek: nezkrácený, režim bez přípony "mode" */
        TEST_ASSERT_FALSE_MESSAGE(membrowser_window_test_status_truncated(), msg);
        TEST_ASSERT_TRUE_MESSAGE(mt_mark_in_window("mb.status_mode", w), msg);
        TEST_ASSERT_TRUE_MESSAGE(mt_mark_in_window("mb.status_dmd", w), msg);
        TEST_ASSERT_TRUE_MESSAGE(ui_test_rect("mb.status_cursor").z <= ui_test_rect("mb.status_mode").x, msg);
        const char *mode = membrowser_window_test_status_mode();
        TEST_ASSERT_NOT_NULL_MESSAGE(mode, msg);
        TEST_ASSERT_TRUE_MESSAGE(strcmp(mode, "MZ-700") == 0 || strcmp(mode, "MZ-800") == 0, mode);

        /* přepínače a stránkování i v nejužším okně */
        mt_click_mark("mb.page_next");
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(0x0400, mt_cursor(0), msg);

        /* 32 bajtů na řádek a zpět: přechodná šířka sloupců okno neroztáhne */
        st->bytes_per_row = 32;
        mt_frames(6);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, min_w, w->Size.x, msg);
        st->bytes_per_row = 16;
        mt_frames(6);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, min_w, w->Size.x, msg);

        /* větší šířka zůstane */
        const float big = floorf(min_w + ui_px(120.0f));
        ImGui::SetWindowSize("###mb_main", ImVec2(big, ui_px(480.0f)));
        mt_frames(4);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, big, w->Size.x, msg);

        /* zpět na minimum; otevřený panel a hledání okno samy rozšíří, aby výpis ani tlačítka hledání nebyly oříznuté
         * (při největším měřítku by okno přesáhlo plochu testu 2400 px, tam se rozšíření neověřuje) */
        ImGui::SetWindowSize("###mb_main", ImVec2(40.0f, ui_px(480.0f)));
        mt_frames(4);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, min_w, w->Size.x, msg);
        mt_click_mark("mb.layers_toggle");
        TEST_ASSERT_TRUE_MESSAGE(st->layers_panel_open, msg);
        mt_frames(6);
        const float with_layers = w->Size.x;
        mt_click_mark("mb.regions_toggle");
        TEST_ASSERT_TRUE_MESSAGE(st->regions_panel_open, msg);
        mt_frames(6);
        const float with_both = w->Size.x;
        printf("S19 scale %.3f: width with Layers %.0f px, with Regions and Layers %.0f px\n", ui_scale_get(), with_layers, with_both);
        if (with_both < ImGui::GetIO().DisplaySize.x - 1.0f) {
            TEST_ASSERT_TRUE_MESSAGE(with_layers > min_w + ui_px(MB_LAYERS_PANEL_MIN_W) - 1.0f, msg);
            TEST_ASSERT_TRUE_MESSAGE(with_both > with_layers + ui_px(MB_REGIONS_PANEL_MIN_W) - 1.0f, msg);
            hex = mt_hex_table_window("mb_main");
            TEST_ASSERT_NOT_NULL(hex);
            TEST_ASSERT_TRUE_MESSAGE(hex->Size.x >= st->hex_content_w - 0.5f, msg);
        }
        /* zavření panelů vrátí šířku před růstem (S20; v S19 okno zůstalo široké) */
        mt_click_mark("mb.layers_toggle");
        mt_frames(6);
        mt_click_mark("mb.regions_toggle");
        TEST_ASSERT_FALSE_MESSAGE(st->layers_panel_open || st->regions_panel_open, msg);
        mt_frames(6);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, min_w, w->Size.x, msg);

        ImGui::SetWindowSize("###mb_main", ImVec2(40.0f, ui_px(480.0f)));
        mt_frames(4);
        st->search_panel_open = true;
        mt_frames(6);
        const float with_search = w->Size.x;
        printf("S19 scale %.3f: width with the search panel %.0f px\n", ui_scale_get(), with_search);
        if (with_search < ImGui::GetIO().DisplaySize.x - 1.0f) {
            const float r = w->Pos.x + w->Size.x - w->WindowPadding.x;
            TEST_ASSERT_TRUE_MESSAGE(ui_test_rect("mb.search_close").z <= r + 0.5f, msg);
            TEST_ASSERT_TRUE_MESSAGE(ui_test_rect("mb.search_all").z <= ui_test_rect("mb.search_close").x, msg);
        }
        st->search_panel_open = false;
        mt_frames(2);
    }
}

/**
 * @brief S20: okno roste pro panely a hledání doleva (pravý okraj a přepínač na místě) a po zavření se šířka vrátí.
 *
 * Okno na výchozí šířce u pravé části plochy: zapnutí Layers, pak Regions
 * a otevření hledání okno rozšíří, pravý okraj okna i poloha přepínače
 * v řádku nabídky zůstanou (přepínač zůstane pod myší); zavření vrátí
 * šířku před růstem a pravý okraj zůstane. Okno, jehož šířku uživatel po
 * růstu změnil, se po zavření nevrací. Okno u levého okraje plochy se
 * posune jen tolik, aby celé zůstalo v ploše. Přepnutí na 32 bajtů na
 * řádek s otevřeným panelem šířku nevrací. Čtyři měřítka (u největšího
 * jen tam, kde se okno do plochy testu vejde).
 */
static void test_s20_mb_grows_left(void)
{
    for (int s = 0; s < MT_S19_SCALES; s++) {
        mt_s19_restart(s);
        s_mb_main_pos_free = true;
        char msg[192];
        mt_mb_open(REGION_KIND_LOGICAL, 0x0300);
        mt_frames(3);
        ImGuiWindow *w = ImGui::FindWindowByName("###mb_main");
        TEST_ASSERT_NOT_NULL(w);
        st_MEMBROWSER_STATE *st = membrowser_window_test_state(0);
        const float disp_w = ImGui::GetIO().DisplaySize.x;
        ImGui::SetWindowPos("###mb_main", ImVec2(floorf(disp_w - w->Size.x - 40.0f), 100.0f));
        mt_frames(4);
        const float w0 = w->Size.x;
        const float r0 = w->Pos.x + w->Size.x;
        const ImVec4 lt0 = ui_test_rect("mb.layers_toggle");
        const ImVec4 rt0 = ui_test_rect("mb.regions_toggle");

        mt_click_mark("mb.layers_toggle");
        mt_frames(6);
        TEST_ASSERT_TRUE(st->layers_panel_open);
        const float w1 = w->Size.x;
        snprintf(msg, sizeof(msg), "scale %.3f: Layers: width %.0f -> %.0f, right edge %.1f -> %.1f, toggle x %.1f -> %.1f",
                 ui_scale_get(), w0, w1, r0, w->Pos.x + w->Size.x, lt0.x, ui_test_rect("mb.layers_toggle").x);
        printf("S20 %s\n", msg);
        TEST_ASSERT_TRUE_MESSAGE(w1 > w0 + 1.0f, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, r0, w->Pos.x + w->Size.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, lt0.x, ui_test_rect("mb.layers_toggle").x, msg);

        const bool both_fit = w1 + ui_px(MB_REGIONS_PANEL_MIN_W) + ui_px(60.0f) < r0;
        if (both_fit) {
            mt_click_mark("mb.regions_toggle");
            mt_frames(6);
            snprintf(msg, sizeof(msg), "scale %.3f: Regions: width %.0f, right edge %.1f, toggle x %.1f -> %.1f", ui_scale_get(),
                     w->Size.x, w->Pos.x + w->Size.x, rt0.x, ui_test_rect("mb.regions_toggle").x);
            printf("S20 %s\n", msg);
            TEST_ASSERT_TRUE_MESSAGE(w->Size.x > w1 + 1.0f, msg);
            TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, r0, w->Pos.x + w->Size.x, msg);
            TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, rt0.x, ui_test_rect("mb.regions_toggle").x, msg);
            mt_click_mark("mb.regions_toggle");
            mt_frames(6);
            TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, w1, w->Size.x, msg);
        }
        mt_click_mark("mb.layers_toggle");
        mt_frames(6);
        snprintf(msg, sizeof(msg), "scale %.3f: closed: width %.0f (before %.0f), right edge %.1f (before %.1f)", ui_scale_get(),
                 w->Size.x, w0, w->Pos.x + w->Size.x, r0);
        printf("S20 %s\n", msg);
        TEST_ASSERT_FALSE(st->layers_panel_open || st->regions_panel_open);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, w0, w->Size.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, r0, w->Pos.x + w->Size.x, msg);

        /* hledání */
        st->search_panel_open = true;
        mt_frames(6);
        const float ws = w->Size.x;
        snprintf(msg, sizeof(msg), "scale %.3f: search: width %.0f, right edge %.1f", ui_scale_get(), ws, w->Pos.x + w->Size.x);
        printf("S20 %s\n", msg);
        TEST_ASSERT_TRUE_MESSAGE(ws > w0 + 1.0f, msg);
        if (ws < r0 - 1.0f) TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, r0, w->Pos.x + w->Size.x, msg); /* jinak u levého okraje plochy */
        const float rs = w->Pos.x + w->Size.x;
        st->search_panel_open = false;
        mt_frames(6);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, w0, w->Size.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, rs, w->Pos.x + w->Size.x, msg);
        ImGui::SetWindowPos("###mb_main", ImVec2(r0 - w0, 100.0f));
        mt_frames(2);

        /* šířka změněná uživatelem po růstu se nevrací */
        mt_click_mark("mb.layers_toggle");
        mt_frames(6);
        const float user_w = floorf(w->Size.x + ui_px(30.0f));
        ImGui::SetWindowSize("###mb_main", ImVec2(user_w, w->Size.y));
        mt_frames(2);
        mt_click_mark("mb.layers_toggle");
        mt_frames(6);
        snprintf(msg, sizeof(msg), "scale %.3f: resized by the user to %.0f, after closing %.0f", ui_scale_get(), user_w, w->Size.x);
        printf("S20 %s\n", msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, user_w, w->Size.x, msg);

        /* 32 bajtů na řádek s otevřeným panelem: minimum klesne, šířka se nevrací */
        ImGui::SetWindowSize("###mb_main", ImVec2(w0, w->Size.y));
        mt_frames(4);
        mt_click_mark("mb.layers_toggle");
        mt_frames(6);
        const float wl = w->Size.x;
        st->bytes_per_row = 32;
        mt_frames(40);
        snprintf(msg, sizeof(msg), "scale %.3f: 32 bytes per row with Layers: width %.0f (was %.0f)", ui_scale_get(), w->Size.x, wl);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, wl, w->Size.x, msg);
        st->bytes_per_row = 16;
        mt_frames(6);
        mt_click_mark("mb.layers_toggle");
        mt_frames(6);

        /* u levého okraje plochy: okno se posune jen tolik, aby v ní bylo celé */
        ImGui::SetWindowSize("###mb_main", ImVec2(w0, w->Size.y));
        ImGui::SetWindowPos("###mb_main", ImVec2(ui_px(20.0f), 100.0f));
        mt_frames(4);
        mt_click_mark("mb.layers_toggle");
        mt_frames(6);
        snprintf(msg, sizeof(msg), "scale %.3f: at the left edge: x %.1f, width %.0f", ui_scale_get(), w->Pos.x, w->Size.x);
        printf("S20 %s\n", msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, 0.0f, w->Pos.x, msg);
        TEST_ASSERT_TRUE_MESSAGE(w->Size.x > w0 + 1.0f, msg);
        const float r_edge = w->Pos.x + w->Size.x;
        mt_click_mark("mb.layers_toggle");
        mt_frames(6);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, w0, w->Size.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, r_edge, w->Pos.x + w->Size.x, msg);
        s_mb_main_pos_free = false;
    }
}

/**
 * @brief [měření] Souřadnice prvků okna při měřítku 1,0 a výchozí velikosti pro skript zkoušky myší (MZTEST_MB_MARKS=1).
 *
 * Neověřuje nic; vypíše středy značek ui_test_mark() relativně k levému
 * hornímu rohu okna (hlavní okno, nabídky, panel hledání, panely, modály).
 */
static void test_mb_marks_report(void)
{
    if (mt_env_int("MZTEST_MB_MARKS", 0) == 0) TEST_IGNORE_MESSAGE("set MZTEST_MB_MARKS=1 to print the coordinates");
    mt_mb_open(REGION_KIND_LOGICAL, 0x1200);
    ImGuiWindow *w = ImGui::FindWindowByName("###mb_main");
    TEST_ASSERT_NOT_NULL(w);
    printf("WINDOW %d x %d\n", (int)w->Size.x, (int)w->Size.y);
    const char *const bar[] = { "mb.menu_file", "mb.menu_edit", "mb.menu_view", "mb.region_combo", "mb.goto", "mb.goto_go",
                                "mb.edit_toggle", "mb.search_btn", "mb.page_prev", "mb.page_next", "mb.regions_toggle",
                                "mb.layers_toggle", "mb.hex_cursor", "mb.status_cursor" };
    for (const char *m : bar) mt_print_mark(m, w);
    ImVec4 hex, dec;
    ui_widgets_test_hexdec_rects(&hex, &dec);
    printf("MARK %-24s %d,%d\n", "goto.hex", (int)((hex.x + hex.z) * 0.5f - w->Pos.x), (int)((hex.y + hex.w) * 0.5f - w->Pos.y));
    printf("MARK %-24s %d,%d\n", "goto.dec", (int)((dec.x + dec.z) * 0.5f - w->Pos.x), (int)((dec.y + dec.w) * 0.5f - w->Pos.y));
    mt_click_mark("mb.menu_file");
    mt_frames(2);
    mt_print_mark("mb.file_load", w);
    mt_print_mark("mb.file_save", w);
    mt_key(ImGuiKey_Escape, false);
    mt_click_mark("mb.menu_edit");
    mt_frames(2);
    const char *const edit[] = { "mb.edit_mode", "mb.edit_fill", "mb.edit_undo", "mb.edit_redo", "mb.edit_annot" };
    for (const char *m : edit) mt_print_mark(m, w);
    mt_key(ImGuiKey_Escape, false);
    mt_click_mark("mb.menu_view");
    mt_frames(2);
    const char *const view[] = { "mb.view_enc", "mb.view_bpr", "mb.view_ascii", "mb.view_regions", "mb.view_layers", "mb.view_search" };
    for (const char *m : view) mt_print_mark(m, w);
    mt_key(ImGuiKey_Escape, false);

    st_MEMBROWSER_STATE *st = membrowser_window_test_state(0);
    st->search_panel_open = true;
    st->search_type = MEMBROWSER_SEARCH_BYTES;
    st->regions_panel_open = true;
    st->layers_panel_open = true;
    mt_frames(3);
    const char *const panels[] = { "mb.search_type", "mb.search_hex", "mb.search_ascii", "mb.search_insert_char", "mb.search_history",
                                   "mb.search_next", "mb.search_prev", "mb.search_all", "mb.search_close", "mb.search_scope",
                                   "mb.search_case", "mb.region_sel", "mb.region_ram", "mb.layers_rec", "mb.layer_x", "mb.snap_take",
                                   "mb.snap_clear", "mb.hex_cursor" };
    for (const char *m : panels) mt_print_mark(m, w);
    st->search_panel_open = false;
    st->regions_panel_open = false;
    st->layers_panel_open = false;
    st->edit_enabled = true;
    mt_frames(3);
    mt_menu_click("mb.menu_edit", "mb.edit_fill");
    mt_frames(3);
    const char *const fill[] = { "mb.fill_mode", "mb.fill_len", "mb.fill_cancel", "mb.fill_ok" };
    for (const char *m : fill) mt_print_mark(m, w);
    mt_key(ImGuiKey_Escape, false);
    st->edit_enabled = false;
    mt_frames(2);
    mt_menu_click("mb.menu_file", "mb.file_save");
    mt_frames(3);
    const char *const save[] = { "mb.save_from", "mb.save_size", "mb.save_cancel", "mb.save_ok" };
    for (const char *m : save) mt_print_mark(m, w);
    mt_key(ImGuiKey_Escape, false);
    mt_frames(2);
    mt_menu_click("mb.menu_edit", "mb.edit_annot");
    mt_frames(3);
    const char *const annot[] = { "mb.annot_text", "mb.annot_delete", "mb.annot_cancel", "mb.annot_save" };
    for (const char *m : annot) mt_print_mark(m, w);
    mt_key(ImGuiKey_Escape, false);
    mt_frames(2);
}

/* ================================================================
 * Cesty s diakritikou (krok S31)
 * ================================================================ */

/** @brief Počet locale, ve kterých běží testy cest s diakritikou. */
#define MT_S31_LOCALES 2
/** @brief Locale testů: "" = jako emulátor po i18n_init(), "C" = CRT bez UTF-8 (LC_ALL=C). */
static const char *const s_s31_locales[MT_S31_LOCALES] = { "", "C" };

/** @brief Založí dočasný adresář s diakritikou ve jméně (g_free, smazat mt_s31_dir_remove()). */
static char *mt_s31_dir_create(void)
{
    char *name = g_strdup_printf("mztest_s31_paměť-ř_%u", (unsigned)g_random_int());
    char *dir = g_build_filename(g_get_tmp_dir(), name, NULL);
    g_free(name);
    TEST_ASSERT_EQUAL_INT(0, g_mkdir_with_parents(dir, 0755));
    return dir;
}

/** @brief Smaže soubory @p names a adresář @p dir; uvolní @p dir. */
static void mt_s31_dir_remove(char *dir, const char *const *names, int count)
{
    for (int i = 0; i < count; i++) {
        char *p = g_build_filename(dir, names[i], NULL);
        g_remove(p);
        g_free(p);
    }
    g_rmdir(dir);
    g_free(dir);
}

/**
 * @brief S31: Memory Browser Save BIN a Load BIN s cestou s diakritikou (membrowser_fileio_save_bytes(), _load_bytes(), _file_size()).
 *
 * Tytéž funkce volají souborový dialog Save a modál rozsahu Load. V locale
 * emulátoru i "C": Save zapíše 16 bajtů regionu Logical Z80 od 4000h do
 * `výpis-č.bin` (obsah = bajty regionu), velikost souboru zjistí g_stat()
 * a Load nahraje 16 bajtů `vzor-ž.bin` od posunu 2 do regionu na 4100h.
 */
static void test_s31_mb_fileio_utf8_path(void)
{
    const int id = mt_region_id(REGION_KIND_LOGICAL, 0);
    TEST_ASSERT_TRUE(id >= 0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(MEMMAP_KIND_RAM, memmap_query(0x4), "4000h is RAM");
    char *dir = mt_s31_dir_create();
    char *out = g_build_filename(dir, "výpis-č.bin", NULL);
    char *in = g_build_filename(dir, "vzor-ž.bin", NULL);
    for (int k = 0; k < MT_S31_LOCALES; k++) {
        const char *loc = setlocale(LC_ALL, s_s31_locales[k]);
        printf("locale '%s' -> %s\n", s_s31_locales[k], loc ? loc : "(null)");
        uint8_t pat[18];
        for (int i = 0; i < 18; i++) pat[i] = (uint8_t)(0x30 + i * 7 + k);
        TEST_ASSERT_EQUAL_INT(16, dbgapi_regions_write(id, 0x4000, pat, 16));
        g_remove(out);
        const bool saved = membrowser_fileio_save_bytes(0, id, out, 0x4000, 16);
        const char *msg = membrowser_status_get_from(0, MB_STATUS_SRC_FILE);
        printf("  save: %d '%s'\n", (int)saved, msg ? msg : "");
        TEST_ASSERT_TRUE_MESSAGE(saved, "membrowser_fileio_save_bytes() wrote the file");
        gchar *data = NULL;
        gsize len = 0;
        TEST_ASSERT_TRUE(g_file_get_contents(out, &data, &len, NULL));
        TEST_ASSERT_EQUAL_UINT(16, (unsigned)len);
        TEST_ASSERT_EQUAL_HEX8_ARRAY(pat, data, 16);
        g_free(data);

        for (int i = 0; i < 18; i++) pat[i] = (uint8_t)(0xA0 + i + k);
        TEST_ASSERT_TRUE(g_file_set_contents(in, (const char *)pat, 18, NULL));
        const uint64_t fsize = membrowser_fileio_file_size(in);
        const bool loaded = membrowser_fileio_load_bytes(0, id, in, 0x4100, 16, 2);
        msg = membrowser_status_get_from(0, MB_STATUS_SRC_FILE);
        printf("  file size %llu, load: %d '%s'\n", (unsigned long long)fsize, (int)loaded, msg ? msg : "");
        TEST_ASSERT_EQUAL_UINT_MESSAGE(18, (unsigned)fsize, "membrowser_fileio_file_size()");
        TEST_ASSERT_TRUE_MESSAGE(loaded, "membrowser_fileio_load_bytes() read the file");
        for (int i = 0; i < 16; i++) TEST_ASSERT_EQUAL_HEX8(pat[2 + i], mt_peek(0x4100 + (uint32_t)i));
    }
    setlocale(LC_ALL, "C");
    const char *const names[] = { "výpis-č.bin", "vzor-ž.bin" };
    mt_s31_dir_remove(dir, names, 2);
    g_free(out);
    g_free(in);
    membrowser_status_clear(0, MB_STATUS_SRC_NONE);
}

/**
 * @brief S31: export Memory Diff do souboru s diakritikou v cestě (táž funkce jako po potvrzení dialogu).
 */
static void test_s31_diff_export_utf8_path(void)
{
    membrowser_diff_window_test_set_only_changed(false);
    static uint8_t a[64], b[64];
    memset(a, 0, sizeof(a));
    memset(b, 0, sizeof(b));
    b[5] = 0x42;
    membrowser_diff_window_test_set_snapshot(0, a, sizeof(a));
    membrowser_diff_window_test_set_snapshot(1, b, sizeof(b));
    s_gui.showMemoryDiffWindow = true;
    mt_frames(3);
    char *dir = mt_s31_dir_create();
    char *path = g_build_filename(dir, "rozdíl-ů.txt", NULL);
    for (int k = 0; k < MT_S31_LOCALES; k++) {
        const char *loc = setlocale(LC_ALL, s_s31_locales[k]);
        printf("locale '%s' -> %s\n", s_s31_locales[k], loc ? loc : "(null)");
        g_remove(path);
        const bool ok = membrowser_diff_window_test_export(path);
        printf("  export: %d\n", (int)ok);
        TEST_ASSERT_TRUE_MESSAGE(ok, "the diff was exported");
        gchar *text = NULL;
        TEST_ASSERT_TRUE(g_file_get_contents(path, &text, NULL, NULL));
        TEST_ASSERT_NOT_NULL_MESSAGE(strstr(text, "00000005: 00 -> 42\n"), text);
        g_free(text);
        mt_frames(2);
        TEST_ASSERT_NULL_MESSAGE(ImGui::GetTopMostPopupModal(), "no Export Error modal");
    }
    setlocale(LC_ALL, "C");
    const char *const names[] = { "rozdíl-ů.txt" };
    mt_s31_dir_remove(dir, names, 1);
    g_free(path);
    membrowser_diff_window_test_set_snapshot(0, NULL, 0);
    membrowser_diff_window_test_set_snapshot(1, NULL, 0);
    s_gui.showMemoryDiffWindow = false;
    mt_frames(2);
}

int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_char_inserter_target_closed);
    RUN_TEST(test_char_inserter_window);
    RUN_TEST(test_char_inserter_read_only_target);
    RUN_TEST(test_diff_window_only_changed);
    RUN_TEST(test_diff_window_live_against_snapshot);
    RUN_TEST(test_diff_only_changed_saved);
    RUN_TEST(test_diff_export_opens_dialog);
    RUN_TEST(test_diff_export_needs_data);
    RUN_TEST(test_s31_diff_export_utf8_path);
    RUN_TEST(test_s31_mb_fileio_utf8_path);
    RUN_TEST(test_file_dialog_ctrl_a_single);
    RUN_TEST(test_scroll_kept_with_two_instances);
    RUN_TEST(test_nav_keys_ignored_in_text_field);
    RUN_TEST(test_nav_keys_do_not_move_imgui_nav);
    RUN_TEST(test_ascii_edit_altgr);
    RUN_TEST(test_click_in_menu_keeps_cursor);
    RUN_TEST(test_keys_under_modal_and_combo);
    RUN_TEST(test_click_last_byte_of_row);
    RUN_TEST(test_status_messages_expire);
    RUN_TEST(test_heatmap_restores_region);
    RUN_TEST(test_heatmap_zoom_saved);
    RUN_TEST(test_heatmap_grid_clipped);
    RUN_TEST(test_heatmap_window_layout);
    RUN_TEST(test_heatmap_empty_state);
    RUN_TEST(test_heatmap_channel_chips);
    RUN_TEST(test_heatmap_reset_asks);
    RUN_TEST(test_heatmap_list_counts);
    RUN_TEST(test_heatmap_esc);
    RUN_TEST(test_heatmap_import_own_export);
    RUN_TEST(test_heatmap_perf_report);
    RUN_TEST(test_mb_window_menus_toolbar);
    RUN_TEST(test_mb_goto_and_pages);
    RUN_TEST(test_mb_read_only_region);
    RUN_TEST(test_mb_first_draw_scrolls_to_cursor);
    RUN_TEST(test_mb_status_per_instance);
    RUN_TEST(test_mb_search_panel);
    RUN_TEST(test_mb_search_hex_tooltip_hover_only);
    RUN_TEST(test_mb_search_two_instances);
    RUN_TEST(test_mb_default_search_type);
    RUN_TEST(test_mb_panels);
    RUN_TEST(test_mb_fill_in_second_instance);
    RUN_TEST(test_mb_fill_esc);
    RUN_TEST(test_mb_fill_and_edit_in_rom);
    RUN_TEST(test_mb_file_results_in_statusline);
    RUN_TEST(test_mb_load_enter_keeps_range_modal);
    RUN_TEST(test_mb_overwrite_question_over_dialog);
    RUN_TEST(test_mb_file_dialog_centred_on_window);
    RUN_TEST(test_mb_annotation_dialog);
    RUN_TEST(test_mb_esc_order);
    RUN_TEST(test_mb_tour_requests);
    RUN_TEST(test_s19_menubar_controls);
    RUN_TEST(test_s19_min_width);
    RUN_TEST(test_s20_mb_grows_left);
    RUN_TEST(test_mb_marks_report);
    const int result = UNITY_END();
    return result;
}
