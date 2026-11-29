/**
 * @file   ui_test_imgui_errors.h
 * @brief  [test] Záznam chyb ImGui (kontroly zásobníků jako "Missing PopFont()") místo assertu.
 *
 * Ladicí build aplikace chybu ImGui ukončí assertem (IM_ASSERT_USER_ERROR).
 * Test ji potřebuje změřit a nahlásit jako neúspěch s textem chyby: záznam
 * vypne assert, bublinu chyby i výpis do ladicího logu a každou chybu
 * zapíše přes g.ErrorCallback. ImGui po zaznamenané chybě stav okna obnoví
 * sám (ErrorRecoveryTryToRecoverWindowState()), test tedy může pokračovat.
 *
 * Jen hlavička s inline funkcemi, vkládá se do testů v tests/ui.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#ifndef UI_TEST_IMGUI_ERRORS_H
#define UI_TEST_IMGUI_ERRORS_H

#include <string.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

/**
 * @brief Zaznamenané chyby ImGui jednoho kontextu.
 *
 * @invariant first je řetězec ukončený nulou; prázdný, dokud count == 0.
 * Vlastník je test (obvykle statická proměnná); záznam musí žít, dokud je
 * zapnutý v kontextu ImGui (uit_errors_capture()).
 */
struct UiTestImguiErrors {
    int count;       /**< počet chyb od zapnutí záznamu */
    char first[256]; /**< text první chyby (oříznutý) */
};

/**
 * @brief Obsluha g.ErrorCallback: zapíše chybu do záznamu.
 * @param ctx       Kontext ImGui (nepoužito).
 * @param user_data Záznam UiTestImguiErrors.
 * @param msg       Text chyby od ImGui.
 */
static inline void uit_errors_callback(ImGuiContext *ctx, void *user_data, const char *msg)
{
    (void)ctx;
    UiTestImguiErrors *rec = (UiTestImguiErrors *)user_data;
    if (!rec) return;
    if (rec->count == 0 && msg) {
        strncpy(rec->first, msg, sizeof(rec->first) - 1);
        rec->first[sizeof(rec->first) - 1] = '\0';
    }
    rec->count++;
}

/**
 * @brief Zapne v aktuálním kontextu ImGui záznam chyb místo assertu a vynuluje záznam.
 * @param rec Záznam (nesmí být NULL); musí žít do zrušení kontextu nebo do dalšího volání.
 * @pre Existuje aktuální kontext ImGui.
 * @post io.ConfigErrorRecoveryEnableAssert, ...EnableTooltip a ...EnableDebugLog jsou false.
 */
static inline void uit_errors_capture(UiTestImguiErrors *rec)
{
    memset(rec, 0, sizeof(*rec));
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigErrorRecoveryEnableAssert = false;
    io.ConfigErrorRecoveryEnableTooltip = false;
    io.ConfigErrorRecoveryEnableDebugLog = false;
    GImGui->ErrorCallback = uit_errors_callback;
    GImGui->ErrorCallbackUserData = rec;
}

/**
 * @brief Ukázal poslední snímek bublinu (okno "##Tooltip_NN", ne bublinu chyby ImGui)?
 * @return true = v posledním snímku bylo aktivní okno bubliny.
 * @pre Existuje aktuální kontext ImGui; volat mezi snímky (po Render() / EndFrame()).
 */
static inline bool uit_tooltip_shown(void)
{
    ImGuiContext &g = *GImGui;
    for (ImGuiWindow *w : g.Windows) {
        if (!(w->Flags & ImGuiWindowFlags_Tooltip) || w->LastFrameActive != g.FrameCount) continue;
        if (strncmp(w->Name, "##Tooltip_", 10) != 0) continue;
        if (strcmp(w->Name, "##Tooltip_Error") == 0 || strcmp(w->Name, "##Tooltip_Hidden") == 0) continue;
        return true;
    }
    return false;
}

#endif /* UI_TEST_IMGUI_ERRORS_H */
