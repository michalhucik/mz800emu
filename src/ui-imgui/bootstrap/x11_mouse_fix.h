/**
 * @file   x11_mouse_fix.h
 * @brief  Oprava tahu oken ImGui (viewportů) pod X11: poloha myši a puštění tlačítek z globálního stavu.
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
 * Platí jen v Linuxu a BSD s ovladačem SDL x11 a se zapnutými viewporty. Ve vývojovém buildu
 * (MZ800EMU_TEST_HOOKS) ji proměnná prostředí MZ800EMU_X11_MOUSE_FIX=0 vypne (pro srovnání při ladění).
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
 * Volat po ImGui_ImplSDL3_NewFrame() a před ImGui::NewFrame(), s aktuálním kontextem ImGui.
 *
 * @param main_window Hlavní okno aplikace (viewport ImGui; vůči němu se počítá poloha umělých událostí).
 */
void x11_mouse_fix_new_frame(SDL_Window *main_window);

#endif /* X11_MOUSE_FIX_H */
