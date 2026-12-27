#include <stdio.h>
#include <SDL3/SDL.h>
#include <stdint.h>
#include <stdlib.h>
#include <glib.h>

#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlrenderer3.h"
#include "imgui_impl_opengl3.h"
#include <stdio.h>
#include <SDL3/SDL.h>
#if defined(IMGUI_IMPL_OPENGL_ES2)
#include <SDL3/SDL_opengles2.h>
#else
#include <SDL3/SDL_opengl.h>
#endif

#include "libs/sdlapp/sdlapp.h"
#include "libs/sdlapp/sdlapp_options.h"
#include "myimgui.h"

#include "main.h"  /* g_sdlapp */
#include "ui-imgui/cmt/cmt_window.h" /* imgui_cmt_window_os_drop_event() */
extern "C" void imgui_filechooser_settings_init(void);

#include "mzarch/mzarch_config.h"
#if MZARCH == 700
#include "ui-imgui/mz700/devices/devices_ui.h"
#endif
#ifdef MZ800EMU_CFG_MCP_SERVER_ENABLED
/* MCP Activity okno (V1.C.2 mutant mcp-server) - init/shutdown ring
 * bufferu pro real-time log MCP akcí. Bootstrap UI vrstva si vlastní
 * lifecycle, vlastní render volá main_window.cpp. */
#include "ui-imgui/mcp_activity/mcp_activity_window.h"
#include "ui-imgui/mcp_activity/action_toast.h"
#endif
#include "ui-imgui/uikit/ui_fonts.h"        /* písma UI (i overlay menu), v každé sestavě */
#include "ui-imgui/uikit/ui_scale.h"        /* měřítko UI */
#include "ui-imgui/uikit/ui_theme.h"        /* vzhled oken (ImGuiStyle z tokenů) */
#include "ui-imgui/uikit/ui_window.h"       /* ui_viewports_sync_order(), ui_viewports_activate_new() */
#include "x11_mouse_fix.h"                  /* tah oken ImGui pod X11 */

/** @brief Volba příkazové řádky, která vnutí měřítko monitoru (pro zkoušky). */
#define MYIMGUI_OPT_UI_DPI_SCALE "--ui-dpi-scale"

/**
 * @brief Měřítko monitoru vnucené volbou --ui-dpi-scale.
 *
 * Hodnotu čte z příkazové řádky při každém volání (levné, volá se jen při
 * startu a při změně měřítka monitoru). Desetinný oddělovač je tečka bez
 * ohledu na locale.
 *
 * @return Vnucené měřítko v rozsahu UI_SCALE_MONITOR_MIN až UI_SCALE_MONITOR_MAX;
 *         0 = volba chybí nebo má neplatnou hodnotu (neplatná hodnota se ohlásí
 *         chybovou hláškou a měřítko se bere z monitoru).
 */
static float myimgui_forced_monitor_scale(void)
{
    const char *opt = sdlapp_option_value(MYIMGUI_OPT_UI_DPI_SCALE);
    if (!opt) return 0.0f;
    gchar *end = NULL;
    const double v = g_ascii_strtod(opt, &end);
    if (end == opt || *end != '\0' || !(v >= UI_SCALE_MONITOR_MIN && v <= UI_SCALE_MONITOR_MAX))
    {
        static bool reported = false;
        if (!reported)
        {
            SDLAPP_ERROR("Invalid " MYIMGUI_OPT_UI_DPI_SCALE " value '%s' (expected a number from %.1f to %.1f); using the monitor scale.",
                         opt, (double)UI_SCALE_MONITOR_MIN, (double)UI_SCALE_MONITOR_MAX);
            reported = true;
        }
        return 0.0f;
    }
    return (float)v;
}

/**
 * @brief Zjistí měřítko monitoru hlavního okna a přenese měřítko UI do ImGui.
 *
 * Měřítko je vnucená hodnota (--ui-dpi-scale), jinak
 * SDL_GetWindowDisplayScale() daného okna dělené hustotou pixelů okna
 * (ui_scale_monitor_from_window(); liší se jen u okna s vysokou hustotou
 * pixelů na macOS); selže-li dotaz nebo okno chybí,
 * vyjde 1,0 (neplatnou hodnotu nahrazuje ui_scale_set_monitor()).
 *
 * @param sdl_window Hlavní okno; NULL = bez okna.
 * @pre UI vlákno, aktuální kontext ImGui; mimo kreslení overlay menu.
 * @post ui_scale_get() odpovídá monitoru okna a styl ImGui nese měřítko písma.
 */
static void myimgui_update_ui_scale(SDL_Window *sdl_window)
{
    float scale = myimgui_forced_monitor_scale();
    if (scale <= 0.0f && sdl_window)
        scale = ui_scale_monitor_from_window(SDL_GetWindowDisplayScale(sdl_window), SDL_GetWindowPixelDensity(sdl_window));
    ui_scale_set_monitor(scale);
    ui_scale_apply_to_imgui();
}

static ImVec4 default_bg_color = ImVec4(0.45f, 0.55f, 0.60f, 1.00f);

ImFont *myimgui_get_monospace_font(void)
{
    return ui_font_mono();
}

/**
 * @brief Naplní atlas písem ImGui písmy UI a ohlásí chybějící soubory.
 *
 * Písma (Inter jako základní, JetBrains Mono, Inter SemiBold, ikony Lucide
 * a sloučené zdroje) přidává ui_fonts_load() z adresáře ui_resources/imgui
 * relativně k home_dir (adresář binárky, případně --home-dir); skladba
 * písem je popsaná v ui-imgui/uikit/ui_fonts.h. Stejná písma používá
 * overlay menu.
 *
 * Chování při chybě: chybějící soubor písma nikdy neukončí proces.
 * - Chybí-li základní písmo (Inter-Regular.ttf), vypíše se chybová hláška
 *   s hledanou cestou a radou (--home-dir) a jako základní se použije
 *   vestavěné písmo ImGui. UI je pak použitelné, ale bez národních znaků;
 *   chybějící ui_resources/ znamená i chybějící obrázky.
 * - Chybí-li jiný soubor, tiše se přeskočí; myimgui_get_monospace_font()
 *   pak může vracet NULL.
 *
 * @param io ImGui IO aktuálního kontextu; jeho atlas (io.Fonts) se naplní.
 *
 * @pre Existuje aktuální ImGui kontext, jeho atlas je prázdný a g_sdlapp->paths je inicializované.
 * @post io.Fonts obsahuje aspoň jedno písmo (základní je na indexu 0).
 * @note Volat jen z hlavního (UI) vlákna.
 */
void myimgui_set_fonts(ImGuiIO &io)
{
    char *res_dir = sdlapp_paths_resolve_home(g_sdlapp->paths, "ui_resources/imgui");
    if (!ui_fonts_load(io.Fonts, res_dir))
    {
        char *font_path = sdlapp_paths_resolve_home(g_sdlapp->paths, "ui_resources/imgui/fonts/" UI_FONTS_BASE_FILE);
        SDLAPP_ERROR("UI font not found: %s", font_path);
        SDLAPP_ERROR("The 'ui_resources' directory was not found in the home directory (%s). "
                     "By default that is the directory of the executable; use "
                     "--home-dir <dir> to point to the directory that contains "
                     "'ui_resources'. Falling back to the built-in font.",
                     g_sdlapp->paths->home_dir);
        g_free(font_path);
    }
    g_free(res_dir);
}

static gboolean myimgui_init_for_sdl3_sdlrenderer(SdlAppWindow *win, gpointer user_data)
{
    (void)user_data;

    if (!win)
        return FALSE;

    SDL_Window *sdl_window = win->sdl_window;
    if (!sdl_window)
    {
        SDLAPP_ERROR("Can't create SDL_Window: %s", SDL_GetError());
        return FALSE;
    };

    SDL_Renderer *sdl_renderer = win->sdl_renderer;
    if (!sdl_renderer)
    {
        SDLAPP_ERROR("Can't create SDL_Renderer: %s", SDL_GetError());
        return FALSE;
    };

    // Setup Dear ImGui context
    IMGUI_CHECKVERSION();
    ImGuiContext *ctx = ImGui::CreateContext();
    if (!ctx)
    {
        SDLAPP_ERROR("Failed to create ImGui context");
        return false;
    };

    ImGui::SetCurrentContext(ctx);
    imgui_filechooser_settings_init();
    ImGuiIO &io = ImGui::GetIO();
    (void)io;
    io.IniFilename = nullptr;                             // We don't want to save settings
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard; // Enable Keyboard Controls
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;  // Enable Gamepad Controls
    /* Docking ZÁMĚRNĚ VYPNUTO - okna debuggeru/HW panelů nejsou
     * navržena pro docking ergonomii (= různé sizing constraints, layout
     * persistence per-window, multi-viewport mode plovoucí okna). Pokud
     * by se v budoucnu chtělo docking opt-in pro vybrané okno, dělá se
     * to per-window přes ImGuiWindowFlags_None místo NoDocking. */
    // io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    // Multi-Viewport - není podporováno

    /* vzhled oken z tokenů (ui_theme.h); měřítko doplní myimgui_update_ui_scale() níže */
    ui_theme_apply(1.0f);

    if (!ImGui_ImplSDL3_InitForSDLRenderer(sdl_window, sdl_renderer))
    {
        SDLAPP_ERROR("ImGui_ImplSDL3_InitForSDLRenderer failed!");
        return false;
    };

    if (!ImGui_ImplSDLRenderer3_Init(sdl_renderer))
    {
        SDLAPP_ERROR("ImGui_ImplSDLRenderer3_Init failed!");
        return false;
    };

    myimgui_set_fonts(io);

    /* Měřítko UI podle monitoru hlavního okna (nebo vnucené volbou --ui-dpi-scale). */
    myimgui_update_ui_scale(sdl_window);

    return TRUE;
}

static gboolean myimgui_init_for_sdl3_opengl(SdlAppWindow *win, gpointer user_data)
{
    (void)user_data;

    if (!win)
        return FALSE;

    SDL_Window *sdl_window = win->sdl_window;
    if (!sdl_window)
    {
        SDLAPP_ERROR("Can't create SDL_Window: %s", SDL_GetError());
        return FALSE;
    };

    SDL_GLContext gl_context = win->gl_context;
    if (!gl_context)
    {
        SDLAPP_ERROR("Failed to get GL context");
        return false;
    };

    // Setup Dear ImGui context
    IMGUI_CHECKVERSION();
    ImGuiContext *ctx = ImGui::CreateContext();
    if (!ctx)
    {
        SDLAPP_ERROR("Failed to create ImGui context");
        return false;
    };

    ImGui::SetCurrentContext(ctx);
    imgui_filechooser_settings_init();
    ImGuiIO &io = ImGui::GetIO();
    (void)io;
    // io.IniFilename = nullptr;                             // We don't want to save settings
    /* IniFilename — ImGui si pointer drží během celého life cyklu, takže ho
     * udržujeme ve static stringu. CLI option --imgui-ini přebíjí default
     * (cfg-dir/mz<arch>emu-imgui.ini). */
    static char *s_imgui_ini_path = nullptr;
    if (!s_imgui_ini_path) {
        const char *opt_path = sdlapp_option_value("--imgui-ini");
        if (opt_path) {
            s_imgui_ini_path = g_strdup(opt_path);
        } else {
            s_imgui_ini_path = sdlapp_paths_resolve_cfg(
                g_sdlapp->paths, MZARCH_NAME "emu-imgui.ini");
        }
    }
    io.IniFilename = s_imgui_ini_path;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard; // Enable Keyboard Controls
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;  // Enable Gamepad Controls
                                                          //    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;     // Enable Docking
    io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;   // Enable Multi-Viewport / Platform Windows
    // io.ConfigViewportsNoAutoMerge = true;
    // io.ConfigViewportsNoTaskBarIcon = true;

    /* vzhled oken z tokenů (ui_theme.h); měřítko doplní myimgui_update_ui_scale() níže. Okna ve vlastních
     * viewportech potřebují WindowRounding 0 a neprůhledné WindowBg; obojí drží ui_theme_apply(). */
    ui_theme_apply(1.0f);

    if (!ImGui_ImplSDL3_InitForOpenGL(sdl_window, gl_context))
    {
        SDLAPP_ERROR("ImGui_ImplSDL3_InitForOpenGL failed!");
        return false;
    };

// Decide GL+GLSL versions
#if defined(IMGUI_IMPL_OPENGL_ES2)
    // GL ES 2.0 + GLSL 100 (WebGL 1.0)
    const char *glsl_version = "#version 100";
#elif defined(IMGUI_IMPL_OPENGL_ES3)
    // GL ES 3.0 + GLSL 300 es (WebGL 2.0)
    const char *glsl_version = "#version 300 es";
#elif defined(__APPLE__)
    // GL 3.2 Core + GLSL 150
    const char *glsl_version = "#version 150";
#else
    // GL 3.0 + GLSL 130
    const char *glsl_version = "#version 130";
#endif

    if (!ImGui_ImplOpenGL3_Init(glsl_version))
    {
        SDLAPP_ERROR("ImGui_ImplOpenGL3_Init failed!");
        return false;
    };

    myimgui_set_fonts(io);

    /* Měřítko UI podle monitoru hlavního okna (nebo vnucené volbou --ui-dpi-scale). */
    myimgui_update_ui_scale(sdl_window);

    return TRUE;
}

gboolean myimgui_init_cb(SdlAppWindow *win, gpointer user_data)
{
    if (!win)
    {
        SDLAPP_ERROR("Window is NULL");
        return false;
    }

    gboolean result = true;

    switch (win->renderer_type)
    {
    case SDLAPP_RENDERER_SDL:
        result = myimgui_init_for_sdl3_sdlrenderer(win, user_data);
        break;
    case SDLAPP_RENDERER_OPENGL:
        result = myimgui_init_for_sdl3_opengl(win, user_data);
        break;
    default:
        SDLAPP_ERROR("Unsupported renderer type: %d", win->renderer_type);
        result = false;
        break;
    };

    if (!result)
    {
        SDLAPP_ERROR("Failed to initialize ImGui for renderer type: %d", win->renderer_type);
        return false;
    };

    MyImGui *gui = g_new0(MyImGui, 1);
    if (!gui)
    {
        SDLAPP_ERROR("Failed to allocate memory for MyImGuiData");
        return false;
    };
    gui->app = win->manager->app;
    gui->win = win;
    ImGuiContext *ctx = ImGui::GetCurrentContext();
    gui->ctxptr = ctx;

    gpointer old_gui_data = sdlapp_window_set_gui_data(win, gui);
    if (old_gui_data)
    {
        SDLAPP_ERROR("GUI data already set for window: %s", win->name);
        sdlapp_window_set_gui_data(win, old_gui_data);
        ImGui::DestroyContext(ctx);
        g_free(gui);
        return false;
    };

    gui->use_bg_color = true;
    gui->bg.r = default_bg_color.x;
    gui->bg.g = default_bg_color.y;
    gui->bg.b = default_bg_color.z;
    gui->bg.a = default_bg_color.w;

    gui->event_cb = NULL;
    gui->render_cb = NULL;

    /*
     * Default visibility flagy. Všechna okna startují closed (= user
     * je otevírá explicitně přes menu nebo zkratku). CPU Registers
     * se otevírá přes menu "Debugger -> CPU Registers" nebo Alt+R.
     * (V3.3 změna - Michal 2026-05-11: nezobrazovat automaticky.)
     */
    gui->showCpuWindow = false;
    gui->showStackWindow = false;
    /* V8: Stack Regions samostatné okno - default closed, user otevírá přes
     * menu Debugger -> Stack Regions nebo Alt+Shift+S. Persistence přes
     * [STACK_PANEL] sekci cfgmain.ini (viz dbg_stack_panel_cfg_init). */
    gui->showStackRegionsWindow = false;
    /* V9: Stack History samostatné okno - default closed, user otevírá přes
     * menu Debugger -> Stack History nebo Alt+Shift+H. Persistence přes
     * [STACK_PANEL] show_history_window. */
    gui->showStackHistoryWindow = false;
    /* RAM Write Log - default closed; menu Debugger -> RAM Write Log nebo
     * "Who wrote this byte?" v Memory Browseru. Viditelnost se neukládá. */
    gui->showRamlogWindow = false;
    /* Memory Search - default closed; menu Debugger -> Memory Search nebo
     * Alt+Shift+E. Viditelnost se neukládá (nastavení okna ano, sekce
     * [MEMSEARCH_WINDOW]). */
    gui->showMemorySearchWindow = false;
    /* Callstack (mutant callstack Fáze 2C): samostatné plovoucí okno se
     * shadow stackem volání. Default closed, user otevírá přes menu
     * Debugger -> Callstack. */
    gui->showCallstackWindow = false;

    /* Per-chip-panels F1 scaffold: per-chip detail panely (CTC 8253,
     * PPI 8255, Z80 PIO, PSG SN76489). Default closed, user otevírá přes
     * menu Debugger -> CTC/PPI/PIO/PSG State nebo zkratky Alt+Shift+C/I/Z/G.
     * Visibilita se v F1 nepersistuje (= chování konzistentní s FDC State
     * a Callstack), persistence případně přidaná v F6 docs fázi. */
    gui->showCtcStateWindow = false;
    gui->showPpiStateWindow = false;
    gui->showPiozStateWindow = false;
    gui->showPsgStateWindow = false;

    /* gdg-panel F1 scaffold: GDG (Graphic Display Generator) custom video
     * LSI inspector. Per-arch dispatch v gdg_window.cpp (MZ-700 / MZ-800 /
     * MZ-1500 mají různý state). Default closed, user otevírá přes menu
     * Debugger -> GDG State nebo zkratku Alt+Shift+V (V = Video). */
    gui->showGdgStateWindow = false;

    /* PCG Editor (prohlížeč znaků PCG MZ-1500): výchozí zavřené, otevírá se
     * z menu Debugger -> PCG Editor, zkratkou Alt+Shift+X nebo z Memory Browseru. */
    gui->showPcgEditorWindow = false;

    /* Character Generator (prohlížeč znaků CG-RAM, CG-ROM a PCG-700): výchozí zavřené,
     * otevírá se z menu Debugger -> Chips -> Character Generator nebo zkratkou Alt+X. */
    gui->showCgEditorWindow = false;

    /* VRAM Viewer (prohlížeč VRAM MZ-800): výchozí zavřené, otevírá se z menu
     * Debugger -> Chips -> VRAM Viewer nebo zkratkou Alt+Shift+K. */
    gui->showVramViewerWindow = false;

    /* memory-disk-state: storage state inspector okna. Memory Disk State
     * ukazuje stav vsech ramdisku (MZ-1R18 STD + Pezik E8/68), IDE8 State
     * stav IDE8 radice (Master + Slave). Side-effect free read, default
     * closed, user otevira pres menu Debugger nebo Devices. Visibilita se
     * nepersistuje (= konzistentni s FDC State / QDisk State). */
    gui->showRamdiskStateWindow = false;
    gui->showIde8StateWindow = false;

    /* GIDE State (stav karty GIDE): výchozí zavřené, otevírá se z menu Debugger -> Storage
     * nebo z menu karty; viditelnost se neukládá. */
    gui->showGideStateWindow = false;

    /* PSG Audio Scope (psg-audio-scope mutant F1) - samostatné okno pro
     * dynamickou audio analýzu PSG (oscilloscope, plánovaný envelope /
     * piano roll v dalších F-fázích). Default closed, user otevírá přes
     * menu Debugger -> PSG Audio Scope nebo Alt+Shift+A. Visibilita se
     * v F1 nepersistuje (= konzistentní s PSG State a per-chip-panels). */
    gui->showPsgAudioScopeWindow = false;

    /* MCP Activity okno (V1.C.2 mutant mcp-server) - default closed,
     * inicializace ring bufferu se dělá zde aby log_action() byla
     * bezpečně volatelná i pokud okno nikdy nebylo otevřené
     * (= dispatcher feeduje buffer při každém MCP_ACTION broadcastu).
     * Shutdown ring bufferu je v myimgui_destroy_cb. */
    gui->showMcpActivityWindow = false;
#if MZARCH == 700
    /* Specifické UI zařízení devbus (okna, položky podmenu HW & Devices). */
    mz700_devices_ui_register();
#endif
#ifdef MZ800EMU_CFG_MCP_SERVER_ENABLED
    mcp_activity_window_init();
    /* V1.C.3 - action toast subsystém pro destruktivní MCP akce. */
    action_toast_init();
#endif

    sdlapp_window_set_event_cb(win, myimgui_event_cb, user_data);
    sdlapp_window_set_render_cb(win, myimgui_render_cb, user_data);
    sdlapp_window_set_destroy_cb(win, myimgui_destroy_cb, user_data);
    sdlapp_window_set_active(win, TRUE);

    return TRUE;
}

void myimgui_event_cb(SdlAppWindow *win, SDL_Event *event, gpointer user_data)
{
    (void)user_data;

    if (!win)
    {
        SDLAPP_ERROR("Window is NULL");
        return;
    }

    MyImGui *gui = (MyImGui *)win->gui_data;
    if (!gui)
    {
        SDLAPP_ERROR("Failed to get GUI data for window: %s", win->name);
        return;
    };

    ImGuiContext *ctx = (ImGuiContext *)gui->ctxptr;
    if (!ctx)
    {
        SDLAPP_ERROR("Failed to get ImGui context");
        return;
    };

    ImGui::SetCurrentContext(ctx);
    if (event->type == SDL_EVENT_KEY_DOWN || event->type == SDL_EVENT_KEY_UP)
    {
        /* opravy puštění klávesy pod X11 jen v kopii: emulovaná klávesnice dostane původní událost */
        SDL_Event key_event = *event;
        x11_key_fix_event(&key_event, win->sdl_window);
        ImGui_ImplSDL3_ProcessEvent(&key_event);
    }
    else
    {
        ImGui_ImplSDL3_ProcessEvent(event);
    }
    x11_mouse_fix_event(event);
    // ImGuiIO &io = ImGui::GetIO();
    // (void)io;

    /* soubor přetažený z OS: poloha i soubory pro okno Virtual CMT;
     * všechny události SDL (i oken viewportů ImGui) jdou přes hlavní okno sdlapp */
    switch (event->type)
    {
        case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
            /* Změna měřítka monitoru hlavního okna (přesun na jiný monitor, změna
             * v nastavení systému). Okna viewportů ImGui mají vlastní události
             * téhož typu; měřítko UI se řídí jen hlavním oknem. */
            if (win->sdl_window && event->window.windowID == SDL_GetWindowID(win->sdl_window))
            {
                myimgui_update_ui_scale(win->sdl_window);
            }
            break;
        case SDL_EVENT_DROP_BEGIN:
        case SDL_EVENT_DROP_POSITION:
        case SDL_EVENT_DROP_FILE:
        case SDL_EVENT_DROP_TEXT:
        case SDL_EVENT_DROP_COMPLETE:
            imgui_cmt_window_os_drop_event(event);
            break;
        default:
            break;
    };

    if (gui->event_cb)
    {
        gui->event_cb(win, event, user_data);
    };
}

static void myimgui_rendering_sdl3_sdlrenderer(SdlAppWindow *win, gpointer user_data)
{
    (void)user_data;

    MyImGui *gui = (MyImGui *)win->gui_data;
    ImGuiContext *ctx = (ImGuiContext *)gui->ctxptr;
    SDL_Renderer *sdl_renderer = win->sdl_renderer;

    ImGui::SetCurrentContext(ctx);

    // SDL_SetRenderScale(renderer, io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
    if (gui->use_bg_color)
    {
        SDL_SetRenderDrawColorFloat(sdl_renderer, gui->bg.r, gui->bg.g, gui->bg.b, gui->bg.a);
        SDL_RenderClear(sdl_renderer);
    };

    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), sdl_renderer);
    SDL_RenderPresent(sdl_renderer);
}

static void myimgui_rendering_sdl3_opengl(SdlAppWindow *win, gpointer user_data)
{
    (void)user_data;

    MyImGui *gui = (MyImGui *)win->gui_data;
    ImGuiContext *ctx = (ImGuiContext *)gui->ctxptr;
    SDL_Window *sdl_window = win->sdl_window;

    ImGui::SetCurrentContext(ctx);

    SDL_GL_MakeCurrent(win->sdl_window, win->gl_context);
    ImGuiIO &io = ImGui::GetIO();
    /* DisplaySize je v bodech, framebuffer v pixelech: u okna s vysokou hustotou pixelů (macOS) se liší */
    glViewport(0, 0, (int)(io.DisplaySize.x * io.DisplayFramebufferScale.x), (int)(io.DisplaySize.y * io.DisplayFramebufferScale.y));

    if (gui->use_bg_color)
    {
        glClearColor(gui->bg.r, gui->bg.g, gui->bg.b, gui->bg.a);
        glClear(GL_COLOR_BUFFER_BIT);
    }

    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

    if (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable)
    {
        SDL_Window *backup_current_window = SDL_GL_GetCurrentWindow();
        SDL_GLContext backup_current_context = SDL_GL_GetCurrentContext();
        ImGui::UpdatePlatformWindows();
        ImGui::RenderPlatformWindowsDefault();
        SDL_GL_MakeCurrent(backup_current_window, backup_current_context);
    }

    SDL_GL_SwapWindow(sdl_window);
}

void myimgui_render_cb(SdlAppWindow *win, gpointer user_data)
{
    (void)user_data;

    if (!win)
    {
        SDLAPP_ERROR("Window is NULL");
        return;
    }

    MyImGui *gui = (MyImGui *)win->gui_data;
    if (!gui)
    {
        SDLAPP_ERROR("Failed to get GUI data for window: %s", win->name);
        return;
    };

    ImGuiContext *ctx = (ImGuiContext *)gui->ctxptr;
    if (!ctx)
    {
        SDLAPP_ERROR("Failed to get ImGui context");
        return;
    };

    ImGui::SetCurrentContext(ctx);

    if (win->renderer_type == SDLAPP_RENDERER_SDL)
    {
        ImGui_ImplSDLRenderer3_NewFrame();
    }
    else if (win->renderer_type == SDLAPP_RENDERER_OPENGL)
    {
        ImGui_ImplOpenGL3_NewFrame();
    }
    else
    {
        SDLAPP_ERROR("Unsupported renderer type: %d", win->renderer_type);
        return;
    };

    ImGui_ImplSDL3_NewFrame();
    /* X11: poloha myši a puštění tlačítek z globálního stavu, dokud je tlačítko stisknuté
     * (jinak se tah okna nástroje zasekne, když kurzor vyjede z okna). */
    x11_mouse_fix_new_frame(win->sdl_window);
    /* X11: okno nástroje, které správce oken posunul jinam, než ImGui počítá */
    x11_viewport_pos_fix_new_frame();
    /* Změna ručního měřítka UI (menu, konfigurace) se přenáší sem: mimo
     * snímek, tedy i mimo kreslení overlay menu. */
    ui_scale_apply_pending();
    /* Podřízené okno systému (modál, popup) leží nad rodičem i tehdy, když systém aktivoval rodiče později:
     * bez toho by ImGui v ploše rodiče hledalo okno pod myší v rodiči a modál by nereagoval (S16). */
    ui_viewports_sync_order();
    ImGui::NewFrame();

    // zacatek kresleni ImGui
    if (gui->render_cb)
    {
        gui->render_cb(win, user_data);
    }
    else
    {
        ImGui::ShowDemoWindow();
    };

    /* Nové okno nástroje s fokusem ImGui se ukáže s aktivací okna systému: bez ní by ho hlavní okno překrylo,
     * jakmile zanikne aktivní okno nabídky, ze které se otevřelo (S18). */
    ui_viewports_activate_new();

    // Rendering
    ImGui::Render();

    // Specificky render pro kazdy backend

    if (win->renderer_type == SDLAPP_RENDERER_SDL)
    {
        myimgui_rendering_sdl3_sdlrenderer(win, user_data);
    }
    else if (win->renderer_type == SDLAPP_RENDERER_OPENGL)
    {
        myimgui_rendering_sdl3_opengl(win, user_data);
    }
}

void myimgui_destroy_cb(SdlAppWindow *win, gpointer user_data)
{
    (void)user_data;

    if (!win)
    {
        SDLAPP_ERROR("Window is NULL");
        return;
    }

    MyImGui *gui = (MyImGui *)win->gui_data;
    if (!gui)
    {
        SDLAPP_ERROR("Failed to get GUI data for window: %s", win->name);
        return;
    };

    /* Úklid ImGui. Chyba (chybějící kontext, neznámý renderer) úklid ImGui
     * vynechá, ale MyImGui se níže odpojí nebo uvolní vždy: dřív tu funkce
     * skončila a win->gui_data i g_gui->win zůstaly nastavené, takže
     * sdlapp_myimgui_video_exit() strukturu hlavního okna neuvolnil. */
    ImGuiContext *ctx = (ImGuiContext *)gui->ctxptr;
    if (!ctx)
    {
        SDLAPP_ERROR("Failed to get ImGui context");
    }
    else if ((win->renderer_type != SDLAPP_RENDERER_SDL) && (win->renderer_type != SDLAPP_RENDERER_OPENGL))
    {
        /* Backend rendereru podle typu okna neznáme, nejde ho tedy ukončit,
         * a kontext s neukončeným backendem zrušit nelze (ImGui to hlídá).
         * Kontext zůstane alokovaný do konce procesu. */
        SDLAPP_ERROR("Unsupported renderer type: %d", win->renderer_type);
    }
    else
    {
        ImGui::SetCurrentContext(ctx);

        if (win->renderer_type == SDLAPP_RENDERER_SDL)
        {
            ImGui_ImplSDLRenderer3_Shutdown();
        }
        else
        {
            ImGui_ImplOpenGL3_Shutdown();
        };

        ImGui_ImplSDL3_Shutdown();

        ImGui::DestroyContext(ctx);
    };

#ifdef MZ800EMU_CFG_MCP_SERVER_ENABLED
    /* MCP Activity okno (V1.C.2) - uvolnit ring buffer a interní GMutex.
     * Volání musí být idempotentní (= povoleno i pokud init nebyl volán). */
    mcp_activity_window_shutdown();
    /* V1.C.3 - action toast subsystém. */
    action_toast_shutdown();
#endif

    win->gui_data = NULL;

    if (gui == g_gui)
    {
        /* Hlavní okno: příznaky oken v g_gui čte i vlákno emulátoru až do
         * svého konce, na který hlavní vlákno čeká teprve po sdlapp_run(),
         * a po něm je čtou háčky save konfigurace UI na hlavním vlákně
         * (cfgmain_exit_finish()). Uvolnění tady nechávalo g_gui ukazovat do
         * uvolněné paměti: zavření okna během inicializace emulátoru
         * poškozovalo haldu (pád, prázdné INI) a uložení INI četlo
         * z uvolněné paměti viditelnost oken. Strukturu jen odpojíme,
         * uvolní ji sdlapp_myimgui_video_exit() (po uložení INI). */
        gui->win = NULL;
        gui->ctxptr = NULL;
        gui->event_cb = NULL;
        gui->render_cb = NULL;
        return;
    };
    g_free(gui);
}

void myimgui_set_bg_clean(MyImGui *gui, bool enabled)
{
    if (!gui)
        return;
    gui->use_bg_color = enabled;
}

gboolean myimgui_get_bg_clean(MyImGui *gui)
{
    if (!gui)
        return false;
    return gui->use_bg_color;
}

void myimgui_set_bg_color(MyImGui *gui, float r, float g, float b, float a)
{
    if (!gui)
        return;
    gui->bg.r = r;
    gui->bg.g = g;
    gui->bg.b = b;
    gui->bg.a = a;
}

void myimgui_get_bg_color(MyImGui *gui, float *r, float *g, float *b, float *a)
{
    if (!gui)
        return;
    *r = gui->bg.r;
    *g = gui->bg.g;
    *b = gui->bg.b;
    *a = gui->bg.a;
}

MyImGuiEventCb myimgui_get_event_cb(MyImGui *gui)
{
    if (!gui)
        return NULL;
    return gui->event_cb;
}

void myimgui_set_event_cb(MyImGui *gui, MyImGuiEventCb event_cb)
{
    if (!gui)
        return;
    gui->event_cb = event_cb;
}

MyImGuiRenderCb myimgui_get_render_cb(MyImGui *gui)
{
    if (!gui)
        return NULL;
    return gui->render_cb;
}

void myimgui_set_render_cb(MyImGui *gui, MyImGuiRenderCb render_cb)
{
    if (!gui)
        return;
    gui->render_cb = render_cb;
}
