/**
 * @file   x11_mouse_fix.h
 * @brief  Opravy oken ImGui (viewportů) pod X11: tah okna, puštění kláves, modifikátory a poloha okna.
 *
 * Problém (Linux, ovladač SDL x11, změřeno pod XWaylandem v GNOME 50): když kurzor při tahu okna
 * vyjede z okna (okno se posouvá o snímek později než myš), SDL přestane posílat
 * SDL_EVENT_MOUSE_MOTION a ztratí se i SDL_EVENT_MOUSE_BUTTON_UP. Někdy po LeaveNotify zruší
 * mouse focus a s ním zachycení myši, jindy pohyby přestanou chodit i se zachycením. Backend
 * ImGui (imgui_impl_sdl3.cpp) při stisknutém tlačítku globální stav myši nečte, takže okno při tahu
 * stojí a UI se chová, jako by tlačítko zůstalo stisknuté.
 *
 * Oprava: dokud je některé tlačítko stisknuté, předá každý snímek backendu ImGui umělou událost
 * pohybu s polohou z SDL_GetGlobalMouseState() a umělé puštění tlačítka, které globální stav
 * hlásí jako puštěné. Jde přes ImGui_ImplSDL3_ProcessEvent(), takže backend drží svůj stav
 * tlačítek (zachycení myši) v souladu. Duplicitní puštění (když skutečná událost dorazí později)
 * ImGui sám zahodí (ImGuiIO::AddMouseButtonEvent, "Filter duplicate").
 *
 * Další opravy (chování zjištěné v mzdisku se SDL 3.4.2 v GNOME pod XWaylandem; v emulátoru [neověřeno]):
 *  - puštění klávesy s ID už zrušeného okna backend zahodí a klávesu drží dál (x11_key_up_window()),
 *  - puštění levého Ctrl po otevření dialogu nese v poli mod pravý Ctrl a ImGui drží Ctrl dál
 *    (x11_key_mods_fix()),
 *  - modifikátory držené při kliku do neaktivního okna se k ImGui nedostanou (doplní je
 *    x11_mouse_fix_new_frame()),
 *  - okno vrácené správcem oken na plochu stojí jinde, než ImGui počítá, a kliky jdou vedle
 *    (x11_pos_watch()).
 *
 * Kromě puštění klávesy ve zrušeném okně (platí všude) platí opravy jen v Linuxu a BSD s ovladačem
 * SDL x11 a se zapnutými viewporty. Ve vývojovém buildu (MZ800EMU_TEST_HOOKS) je proměnná prostředí
 * MZ800EMU_X11_MOUSE_FIX=0 vypne (pro srovnání při ladění).
 *
 * Podklad: emu-experiments, wayland-viewports/research/RESERSE.md, oddíly 4.7 a 4.8.
 *
 * @par Licence:
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */
#ifndef X11_MOUSE_FIX_H
#define X11_MOUSE_FIX_H

#include <SDL3/SDL.h>

/** @brief Počet tlačítek myši, která backend ImGui pro SDL3 sleduje (levé, pravé, prostřední, X1, X2). */
#define X11_MOUSE_FIX_BUTTONS 5

/**
 * @brief Index tlačítka ImGui pro tlačítko SDL (stejné mapování jako imgui_impl_sdl3.cpp).
 * @return 0 až 4, nebo -1 pro tlačítko, které backend nesleduje.
 */
int x11_mouse_fix_imgui_button(Uint8 sdl_button);

/**
 * @brief Tlačítka, která aplikace drží za stisknutá, ale globální stav myši je hlásí jako puštěná.
 *
 * @param tracked_mask Bit n = tlačítko ImGui n je podle událostí SDL stisknuté.
 * @param global_state Stav tlačítek z SDL_GetGlobalMouseState().
 * @return Maska tlačítek ImGui (bit n = tlačítko n), pro která je třeba poslat puštění.
 */
unsigned x11_mouse_fix_released(unsigned tracked_mask, SDL_MouseButtonFlags global_state);

/**
 * @brief Sleduje stisky a puštění tlačítek. Volat pro každou událost SDL předanou backendu ImGui.
 */
void x11_mouse_fix_event(const SDL_Event *event);

/**
 * @brief Doplní polohu myši a puštění tlačítek z globálního stavu.
 *
 * Doplní i držené modifikátory (Ctrl, Shift, Alt, Super) podle SDL_GetModState(); žádný neruší.
 * Bez stisknutého tlačítka nedělá nic.
 *
 * Volat po ImGui_ImplSDL3_NewFrame() a před ImGui::NewFrame(), s aktuálním kontextem ImGui.
 *
 * @param main_window Hlavní okno aplikace (viewport ImGui; vůči němu se počítá poloha umělých událostí).
 */
void x11_mouse_fix_new_frame(SDL_Window *main_window);

/**
 * @brief Okno, kterému patří puštění klávesy (může přijít s ID už zrušeného okna).
 *
 * Zavře-li dialog ve vlastním okně systému stisk klávesy (Enter, Esc), okno zanikne dřív, než X server
 * přesune klávesnici jinam, a SDL ohlásí puštění s ID zrušeného okna. Backend ImGui událost neznámého
 * okna zahodí, klávesu má dál za drženou a její příští stisk nezabere.
 *
 * @param event_window ID okna z události SDL_EVENT_KEY_UP.
 * @param window_known true = okno události patří některému viewportu ImGui.
 * @param main_window  ID hlavního okna aplikace.
 * @return @p event_window, nebo @p main_window, když okno události ImGui nezná.
 */
SDL_WindowID x11_key_up_window(SDL_WindowID event_window, bool window_known, SDL_WindowID main_window);

/**
 * @brief Opraví pole mod události klávesnice podle modifikátorů, které jsou podle událostí držené.
 *
 * Otevře-li zkratka (Ctrl+O) dialog jako nové okno ještě s drženým Ctrl, SDL po změně fokusu srovná
 * modifikátory na obě strany a puštění levého Ctrl hlásí mod = SDL_KMOD_RCTRL. Backend ImGui bere
 * modifikátory jen z pole mod, držel by tedy Ctrl až do další klávesy a klik by byl Ctrl+klik.
 *
 * Opravuje se jen puštění modifikátoru a jen jeho dvojice stran: strana, jejíž klávesa podle @p held
 * není držená, se odebere. Ostatní události a bity (Caps, Num, MODE) zůstanou beze změny.
 *
 * @param held     Držené strany (bity SDL_KMOD_*), stav mezi voláními, začíná nulou; aktualizuje se.
 * @param scancode Klávesa události.
 * @param down     true = stisk (i opakovaný), false = puštění.
 * @param mod      Pole mod události.
 * @return Opravené mod.
 */
SDL_Keymod x11_key_mods_fix(SDL_Keymod *held, SDL_Scancode scancode, bool down, SDL_Keymod mod);

/**
 * @brief Použije x11_key_up_window() a x11_key_mods_fix() na událost klávesy.
 *
 * Volat před ImGui_ImplSDL3_ProcessEvent() s KOPIÍ události, s aktuálním kontextem ImGui: emulovaná
 * klávesnice má dostat původní událost. Jiné události než stisk a puštění klávesy nemění.
 *
 * @param event       Kopie události SDL; může se změnit key.windowID a key.mod.
 * @param main_window Hlavní okno aplikace; NULL = okno události se neopravuje.
 */
void x11_key_fix_event(SDL_Event *event, SDL_Window *main_window);

/** @brief Kolik snímků po sobě musí poloha okna nesouhlasit s ImGui, než ji ImGui převezme. */
#define X11_POS_STABLE_FRAMES 3u

/** @brief Stav hlídání polohy jednoho okna (x11_pos_watch()); vynulovaný = začátek. */
typedef struct st_X11_POS_WATCH {
    int want_x;      /**< poloha, kterou chtěla ImGui v minulém snímku */
    int want_y;      /**< poloha, kterou chtěla ImGui v minulém snímku */
    int os_x;        /**< poloha okna podle SDL v minulém snímku */
    int os_y;        /**< poloha okna podle SDL v minulém snímku */
    unsigned frames; /**< počet snímků po sobě se stejným nesouladem */
} st_X11_POS_WATCH;

/**
 * @brief Rozhodne, zda má ImGui převzít skutečnou polohu okna, které stojí jinde, než ImGui chce.
 *
 * Správce oken (mutter) vrátí okno mimo plochu zpět; chce-li ho ImGui znovu mimo plochu, okno se
 * nepohne a SDL nic neohlásí. Nesoulad se bere jako skutečný, až když obě polohy stojí
 * X11_POS_STABLE_FRAMES snímků: přesun, o který ImGui právě žádá (tah okna), SDL hlásí se zpožděním.
 *
 * @param w      Stav okna; aktualizuje se.
 * @param want_x Poloha, kterou ImGui oknu předala.
 * @param want_y Poloha, kterou ImGui oknu předala.
 * @param os_x   Poloha okna podle SDL.
 * @param os_y   Poloha okna podle SDL.
 * @return true = ImGui má polohu převzít (počítání začíná znovu).
 */
bool x11_pos_watch(st_X11_POS_WATCH *w, int want_x, int want_y, int os_x, int os_y);

/**
 * @brief Použije x11_pos_watch() na okna viewportů ImGui mimo hlavní okno.
 *
 * Stálý nesoulad předá ImGui jako PlatformRequestMove, jako by přišla událost přesunu okna.
 *
 * @pre Po zpracování událostí, před ImGui::NewFrame(), s aktuálním kontextem ImGui.
 */
void x11_viewport_pos_fix_new_frame(void);

#endif /* X11_MOUSE_FIX_H */
