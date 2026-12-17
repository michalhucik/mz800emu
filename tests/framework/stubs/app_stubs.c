/*
 * app_stubs.c — stub implementace pro symboly z UI/SDL/version_check
 *
 * Emulátorové jádro referencuje funkce z UI a SDL vrstev,
 * které v headless testu nepotřebujeme. Tento soubor poskytuje
 * prázdné implementace aby linker byl spokojený.
 *
 * Licence: GPLv3
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>

/* ================================================================
 * sdlapp stubs
 * ================================================================ */

/* SdlApp je typedef na struct v sdlapp.h — nemůžeme ho includovat
 * bez SDL3, ale potřebujeme jen tyto dvě funkce. Přijímají void*. */

int sdlapp_is_running(void *app)
{
    (void)app;
    return 0; /* v testu "neběží" — zabrání nekonečným smyčkám */
}

void sdlapp_quit(void *app)
{
    (void)app;
}

int sdlapp_is_quit_requested(void *app)
{
    (void)app;
    return 0; /* v testu "ukončení nevyžádáno" — neutrální default */
}

/* iface_video_init() registruje callback rozběhu hlavní smyčky; test
 * smyčku nespouští, is_initialized nastaví stub init callbacku videa. */
void sdlapp_set_run_started_callback(void *app, void (*cb)(void *), void *user_data)
{
    (void)app;
    (void)cb;
    (void)user_data;
}

void *sdlapp_get_winmanager(void *app)
{
    (void)app;
    return NULL; /* v testu nemáme window manager */
}

void *sdlapp_winmanager_get_window_by_name(void *wm, const char *name)
{
    (void)wm;
    (void)name;
    return NULL; /* v testu nemáme okna */
}

int sdlapp_send_message_for_SDL_windowID(uint32_t win_id, uint32_t type, int32_t code, void *data1, void *data2)
{
    (void)win_id;
    (void)type;
    (void)code;
    (void)data1;
    (void)data2;
    return 0; /* v testu neposíláme SDL eventy */
}

/* ================================================================
 * version_check stubs
 * ================================================================ */

void version_check_init(void)
{
    /* nic — v testu neprovádíme HTTP kontrolu verze */
}

void version_check_exit(void)
{
    /* nic */
}

/* version_check_branch_* a version_check_report_* — používány
 * v snapshot kódu pro generování version reportu */

void *version_check_report_new(void)
{
    return NULL;
}

void version_check_report_add_branch(void *report, void *branch)
{
    (void)report;
    (void)branch;
}

void *version_check_branch_new(const char *name, const char *version, uint32_t version_int)
{
    (void)name;
    (void)version;
    (void)version_int;
    return NULL;
}

void version_check_branch_set_msg(void *branch, const char *msg)
{
    (void)branch;
    (void)msg;
}

int version_xml_document_parse(const char *xml, void *report)
{
    (void)xml;
    (void)report;
    return -1;
}

/* ================================================================
 * build_revision stubs
 * ================================================================ */

uint32_t build_revision_get_int(void)
{
    return 0;
}

/* automation.c (result.json) uvádí krátký hash commitu buildu. */
const char *build_revision_get_commit_short(void)
{
    return "test";
}

/* ================================================================
 * baseui stubs (filechooser a message dialogy)
 *
 * baseui_tools_* NEJSOU stubovány — ty se linkují z baseui_tools.o
 * ================================================================ */

/* filechooser — v testech neotvíráme souborové dialogy. Všechny stuby jsou
 * weak: test obalu dialogu (test_s28_filechooser.cpp) linkuje skutečný
 * baseui_filechooser.c a imgui_filechooser.cpp, testy okna kazety nahrazují
 * baseui_filechooser_open_files() vlastní definicí (zachytí callback). */

__attribute__((weak)) void *baseui_filechooser_open_file(const char *title, const char *filter)
{
    (void)title;
    (void)filter;
    return NULL;
}

/**
 * @brief Stub: v testu není interaktivní GUI, blokující dialog by nikdo nezavřel.
 * @return false (stejně jako produkční kód v --headless).
 */
__attribute__((weak)) bool baseui_filechooser_can_wait(void)
{
    return false;
}

/** @brief Stub dialogu více souborů: dialog se neotevře (NULL), callback se nevolá. */
__attribute__((weak)) void *baseui_filechooser_open_files(const char *title, const char *filter)
{
    (void)title;
    (void)filter;
    return NULL;
}

__attribute__((weak)) void *baseui_filechooser_open_file_wait(const char *title, const char *filter)
{
    (void)title;
    (void)filter;
    return NULL;
}

/* weak (save_file, open_rw_file, get_extension_ptr, destroy): UI test, který
 * zkoumá, jaký souborový dialog okno otevřelo, a volá jeho zpětné volání
 * (test_d13_windows.cpp, MZF Size Warning), je nahradí vlastní silnou
 * definicí se skutečnou signaturou z baseui_filechooser.h */
__attribute__((weak)) void *baseui_filechooser_save_file(const char *title, const char *filter)
{
    (void)title;
    (void)filter;
    return NULL;
}

__attribute__((weak)) void *baseui_filechooser_open_dir(const char *title)
{
    (void)title;
    return NULL;
}

__attribute__((weak)) void *baseui_filechooser_open_rw_file(const char *title, const char *filter)
{
    (void)title;
    (void)filter;
    return NULL;
}

__attribute__((weak)) const char *baseui_filechooser_get_extension_ptr(void *fc)
{
    (void)fc;
    return NULL;
}

__attribute__((weak)) void baseui_filechooser_destroy(void *fc)
{
    (void)fc;
}

/* zprávy a chyby — v testech jen logujeme na stderr. Signatura musí
 * odpovídat baseui.h (formát + argumenty), jinak volání z jádra
 * (např. zásahy device_request) předá jako text celé číslo. */

void baseui_show_message(bool is_error, char *format, ...)
{
    va_list args;
    va_start(args, format);
    fprintf(stderr, "[stub] baseui_show_message(%d): ", is_error ? 1 : 0);
    vfprintf(stderr, format, args);
    fprintf(stderr, "\n");
    va_end(args);
}

/* weak: test, který ověřuje text zprávy uživateli (test_snapshot_gide.c,
 * test_ui_gide_menu.cpp), ho nahradí vlastní silnou definicí */
__attribute__((weak)) void baseui_show_message_tr(bool is_error, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    fprintf(stderr, "[stub] baseui_show_message_tr(%d): ", is_error ? 1 : 0);
    vfprintf(stderr, format, args);
    fputc(10, stderr);
    va_end(args);
}

/** @brief Stub baseui_translate(): testy běží bez překladu, vrací msgid. */
const char *baseui_translate(const char *msgid)
{
    return msgid;
}

/* weak: UI test, který počítá chybové hlášky jádra (test_d12_debug.cpp), ho
 * nahradí vlastní silnou definicí */
__attribute__((weak)) void baseui_show_error_message(char *format, ...)
{
    va_list args;
    va_start(args, format);
    fprintf(stderr, "[stub] baseui_show_error_message: ");
    vfprintf(stderr, format, args);
    fprintf(stderr, "\n");
    va_end(args);
}

/** @brief Počet volání baseui_cmt_check_mzf_filesize() (testy kontroly velikosti MZF). */
int g_stub_cmt_mzfsize_check_calls = 0;

/**
 * @brief Stub: kontrola velikosti MZF (v GUI dialog opravy) jen počítá volání.
 * @param filename Soubor. @param valid_size Velikost podle hlavičky.
 */
void baseui_cmt_check_mzf_filesize(const char *filename, int valid_size)
{
    (void)filename;
    (void)valid_size;
    g_stub_cmt_mzfsize_check_calls++;
}

/* ================================================================
 * imgui stubs — funkce z ImGui UI které jádro referencuje
 * ================================================================ */

/* weak: UI test, který linkuje skutečný popup MZF Size Warning
 * (cmt_fix_mzfsize.cpp, test_d13_windows.cpp), ho tím nahradí bez kolize symbolů */
__attribute__((weak)) void imgui_cmt_fix_mzfsize_popup_activate(void)
{
    /* nic */
}

/* weak: UI test, který linkuje skutečné okno zpráv (message_window.cpp),
 * ho tím nahradí bez kolize symbolů */
__attribute__((weak)) void imgui_message_vprintf(int type, const char *fmt, va_list args)
{

    (void)type;
    /* v testech přepošleme na stderr */
    vfprintf(stderr, fmt, args);
    fprintf(stderr, "\n");
}

void imgui_version_check_report_done(void *report)
{
    (void)report;
}

/**
 * @brief Stub obsluhy výsledku GIDE > New Image (menu_gide.cpp) pro testy, které linkují device_request_ui.cpp bez menu.
 * @param res Výsledek zásahu (st_DEVICE_REQ_RESULT, nepoužitý).
 * @return false = výsledek kartě nepatří.
 * @note weak: test_ui_gide_menu.cpp linkuje skutečnou definici.
 */
__attribute__((weak)) bool imgui_gide_device_request_result(const void *res)
{
    (void)res;
    return false;
}

__attribute__((weak)) void imgui_filechooser_new(void)
{
    /* nic */
}

/* ================================================================
 * debugger UI stubs — jádro debuggeru volá UI funkce pro
 * zobrazení/skrytí okna, v headless testu jsou nepotřebné.
 * ================================================================ */

/* weak: UI test, který linkuje skutečné okno Debugger (debugger_window.cpp),
 * nese vlastní silnou definici. */
__attribute__((weak)) void ui_debugger_show_main_window(void)
{
    /* nic — v testu nemáme UI */
}

__attribute__((weak)) void ui_debugger_hide_main_window(void)
{
    /* nic */
}

/* Požadavek jádra na otevření okna debuggeru (zásah breakpointu); bez UI nic. */
__attribute__((weak)) void ui_debugger_request_show_main_window(void)
{
    /* nic */
}

/* weak: UI test, který linkuje skutečné okno Breakpoints (bpt_window.cpp),
 * nese vlastní silnou definici. */
__attribute__((weak)) void bpt_state_init(void)
{
    /* nic — v testu nemáme UI breakpointů */
}

/* ================================================================
 * iface_joy stubs (nahrazují iface_joy.o který závisí na SDL3)
 * Deklarace bez #include iface_joy.h — přetáhlo by sdlapp.h
 * s konfliktními typy vůči void* stubům výše.
 * ================================================================ */

bool iface_joy_lowlevel_init(void)
{
    return true;
}

void iface_joy_lowlevel_exit(void)
{
    /* nic */
}

void iface_joy_get_calibration(void)
{
    /* nic */
}

bool iface_joy_init(void)
{
    return true;
}

void iface_joy_exit(void)
{
    /* nic */
}

int iface_joy_open_configured_joyid(int joy_devid)
{
    (void)joy_devid;
    return -1;
}

uint8_t iface_joy_scan(int joy_devid)
{
    (void)joy_devid;
    return 0xff;
}

/* ================================================================
 * Memory Heatmap GUI okno (CDL) - stub pro headless test
 * ================================================================
 * src/emulator/debugger/debugger.c volá tuto funkci pro registraci
 * GUI persistence klíčů do cfgmodule. V testu UI nemáme, takže nic
 * neregistrujeme - testy debugger logiky tím nejsou ovlivněny.
 * weak: UI test, který linkuje skutečné okno Memory Heatmap
 * (mhmap_window.cpp), použije jeho funkci.
 */
__attribute__((weak)) void mhmap_window_register_persistence(void *cmod_void)
{
    (void)cmod_void;
}


/* ================================================================
 *  dasm_window_register_persistence + dasm_window_apply_persisted stub
 * ================================================================
 * Stejně jako mhmap_window_register_persistence - debugger.c volá tyto
 * funkce pro UI persistenci Disassembler V1 okna (mutant
 * disassembler-window-v1). V testech UI nemáme - stuby jsou no-op.
 * weak: UI test, který linkuje skutečné okno Disassembler (dasm_window.cpp),
 * použije jeho funkce.
 */
__attribute__((weak)) void dasm_window_register_persistence(void *cmod_void)
{
    (void)cmod_void;
}

__attribute__((weak)) void dasm_window_apply_persisted(void)
{
}
