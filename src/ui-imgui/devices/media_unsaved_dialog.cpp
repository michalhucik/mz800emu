/**
 * @file media_unsaved_dialog.cpp
 * @brief Dialog zásahu odmítnutého kvůli neuložitelným změnám média (kontrakt v media_unsaved_dialog.h).
 */

#include <stdio.h>
#include <string.h>

#include <string>

// Lokalizace
#include "i18n.h"

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "ui-imgui/imgui_modal.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/devices/media_unsaved_dialog.h"


/** @brief ID popupu nezávislé na překladu titulku. */
#define MEDIA_UNSAVED_POPUP_ID "###media_unsaved"

/** @brief Šířka textu dialogu v logických px (zalomení nezávisí na délce cesty). */
#define MEDIA_UNSAVED_TEXT_W 440.0f

/** @brief Čekající odmítnutý zásah (jen UI vlákno). */
static st_DEVICE_REQ_UNSAVED s_unsaved;
/** @brief true = s_unsaved čeká na rozhodnutí uživatele. */
static bool s_pending = false;
/** @brief true = popup je otevřený (OpenPopup() proběhl). */
static bool s_open = false;

#ifdef MZTEST_HEADLESS
/** @brief [test] Volba pro příští kreslení: 0 = žádná, 1 = Cancel, 2 = zahodit. */
static int s_test_pick = 0;
/** @brief [test] Popisek tlačítka zahození z posledního kreslení. */
static std::string s_test_discard_label;
#endif


void imgui_media_unsaved_dialog_show(const st_DEVICE_REQ_UNSAVED *u)
{
    if (!u) return;
    s_unsaved = *u;
    s_pending = true;
}


/**
 * @brief Přeložené jméno média z dialogu.
 * @param e Selhání uložení.
 * @return Jméno (statický buffer, platí do dalšího volání).
 */
static const char *media_unsaved_dialog_medium(const st_MEDIA_UNSAVED_ERROR *e)
{
    static char buf[64];
    switch (e->kind)
    {
        case MEDIA_UNSAVED_KIND_FDD:
            snprintf(buf, sizeof(buf), _("Floppy drive FDD %d"), e->index);
            break;
        case MEDIA_UNSAVED_KIND_QD:
            snprintf(buf, sizeof(buf), "%s", _("Quick Disk"));
            break;
        case MEDIA_UNSAVED_KIND_MZ1R18:
            snprintf(buf, sizeof(buf), "%s", _("RAM disk MZ-1R18"));
            break;
        case MEDIA_UNSAVED_KIND_PEZIK:
            snprintf(buf, sizeof(buf), "%s", e->index ? _("RAM disk Pezik 0E8h") : _("RAM disk Pezik 68h"));
            break;
        case MEDIA_UNSAVED_KIND_RRD:
            snprintf(buf, sizeof(buf), "RRD 1.1");
            break;
        default:
            snprintf(buf, sizeof(buf), "%s", _("RAM disk"));
            break;
    }
    return buf;
}


/**
 * @brief Popisek tlačítka zahození podle odmítnutého zásahu (tvar _L()).
 * @param action Odmítnutý zásah.
 * @return Přeložený popisek se stabilním ID.
 */
static const char *media_unsaved_dialog_discard_label(en_MEDIA_UNSAVED_ACTION action)
{
    switch (action)
    {
        case MEDIA_UNSAVED_ACTION_EJECT:
            return _L("Eject without saving");
        case MEDIA_UNSAVED_ACTION_REPLACE:
            return _L("Replace without saving");
        case MEDIA_UNSAVED_ACTION_DISCONNECT:
            return _L("Disconnect without saving");
        default:
            return _L("Change without saving");
    }
}


/** @brief Volba uživatele v dialogu. */
typedef enum en_MEDIA_UNSAVED_CHOICE {
    MEDIA_UNSAVED_CHOICE_NONE = 0,  /**< Nic, dialog zůstává. */
    MEDIA_UNSAVED_CHOICE_CANCEL,    /**< Nic neměnit. */
    MEDIA_UNSAVED_CHOICE_DISCARD,   /**< Zásah znovu s výslovným zahozením. */
    MEDIA_UNSAVED_CHOICE_OVERWRITE  /**< Zásah znovu se souhlasem přepsat změněný soubor. */
} en_MEDIA_UNSAVED_CHOICE;


/**
 * @brief Zavře dialog a zapomene odmítnutý zásah.
 * @param choice Volba uživatele (NONE jako CANCEL).
 * @pre Uvnitř BeginPopupModal() dialogu.
 */
static void media_unsaved_dialog_close(en_MEDIA_UNSAVED_CHOICE choice)
{
    ImGui::CloseCurrentPopup();
    ui_modal_consume_keys();
    if (choice == MEDIA_UNSAVED_CHOICE_DISCARD)
        (void)device_request_submit_discard(&s_unsaved);
    else if (choice == MEDIA_UNSAVED_CHOICE_OVERWRITE)
        (void)device_request_submit_overwrite(&s_unsaved);
    s_pending = false;
    s_open = false;
}


void imgui_media_unsaved_dialog(void)
{
    if (!s_pending)
        return;
    if (!s_open)
    {
        /* jen při volnu: OpenPopup() by jiný otevřený modál zavřel (imgui_modal.h) */
        if (!imgui_modal_can_open())
            return;
        ImGui::OpenPopup(MEDIA_UNSAVED_POPUP_ID);
        s_open = true;
    };

    char title[128];
    snprintf(title, sizeof(title), "%s%s", _("Unsaved changes"), MEDIA_UNSAVED_POPUP_ID);
    const ImGuiViewport *vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(title, NULL, ImGuiWindowFlags_AlwaysAutoResize))
    {
        /* popup zavřel někdo jiný: jako Cancel (nic se nemění) */
        s_pending = false;
        s_open = false;
        return;
    };
    const bool appearing = ImGui::IsWindowAppearing();
    const st_MEDIA_UNSAVED_ERROR *e = &s_unsaved.error;
    const float text_w = ui_px(MEDIA_UNSAVED_TEXT_W);

    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + text_w);
    ImGui::TextUnformatted(_("The changes could not be saved, so nothing was changed."));
    ImGui::PopTextWrapPos();
    ui_gap(UI_ROW_GAP);

    /* co se ztratí a proč: médium, soubor (neproporcionálně), důvod (hlášení chyby) */
    const char *labels[3] = {_("Medium"), _("File"), _("Error")};
    ImGui::Dummy(ImVec2(text_w, 0.0f));
    if (ui_form_begin("media_unsaved", labels, 3))
    {
        ui_form_row(labels[0]);
        ImGui::TextUnformatted(e->valid ? media_unsaved_dialog_medium(e) : _("Unknown medium"));
        ui_form_row(labels[1]);
        {
            UiMonoFontScope mono;
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ui_form_control_width());
            ImGui::TextUnformatted((e->valid && e->path[0]) ? e->path : "-");
            ImGui::PopTextWrapPos();
        }
        ui_form_row(labels[2]);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ui_form_control_width());
        ImGui::TextUnformatted((e->valid && e->reason[0]) ? e->reason : _("Unknown error"));
        ImGui::PopTextWrapPos();
        ui_form_end();
    };

    ui_divider();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + text_w);
    const bool file_changed = e->valid && e->file_changed;
    ImGui::TextUnformatted(file_changed
                               ? _("Overwriting the file discards what was written to it in the meantime. "
                                   "Continuing without saving keeps the file as it is now; the unsaved changes of this medium "
                                   "then stay only in the copy.")
                               : _("You can fix the cause (for example make the file writable) and try again, "
                                   "or continue without saving: the unsaved changes of this medium are then lost."));
    ImGui::PopTextWrapPos();

    /* patička (DESIGN 5.4): Cancel vlevo a výchozí (Enter, Esc, počáteční fokus navigace),
     * nevratné "... without saving" vpravo červeně bez Enteru (vzor Delete blocks okna kazety) */
    const char *l_cancel = _L("Cancel");
    const char *l_discard = media_unsaved_dialog_discard_label(s_unsaved.action);
    const char *l_overwrite = _L("Overwrite the file");
    const char *footer[3] = {l_cancel, l_discard, l_overwrite};
    ui_dialog_footer_begin(NULL, footer, file_changed ? 3 : 2);
    bool do_cancel = ui_dialog_footer_button(l_cancel, UI_BUTTON_DEFAULT);
    ui_test_mark("media_unsaved.cancel");
    ImGui::SetItemDefaultFocus();
    /* fokus navigace je vidět i po otevření myší: uživatel vidí, kam jde Enter */
    ImGui::SetNavCursorVisible(true);
    bool do_discard = ui_dialog_footer_button_ex(l_discard, UI_BUTTON_DANGER, false);
    ImGuiID discard_id = ImGui::GetItemID();
    ui_test_mark("media_unsaved.discard");
    bool do_overwrite = false;
    ImGuiID overwrite_id = discard_id;
    if (file_changed)
    {
        do_overwrite = ui_dialog_footer_button_ex(l_overwrite, UI_BUTTON_DANGER, false);
        overwrite_id = ImGui::GetItemID();
        ui_test_mark("media_unsaved.overwrite");
    };
    ui_dialog_footer_end();

    /* Escape = Cancel; Enter = Cancel, pokud fokus navigace nestojí na červeném tlačítku
     * (Enter ze snímku otevření se nepočítá) */
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        do_cancel = true;
    if (!appearing && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))
        && ImGui::GetFocusID() != discard_id && ImGui::GetFocusID() != overwrite_id)
        do_cancel = true;
#ifdef MZTEST_HEADLESS
    s_test_discard_label = l_discard;
    if (s_test_pick == 1) do_cancel = true;
    if (s_test_pick == 2) do_discard = true;
    if (s_test_pick == 3 && file_changed) do_overwrite = true;
    s_test_pick = 0;
#endif
    if (do_cancel)
        media_unsaved_dialog_close(MEDIA_UNSAVED_CHOICE_CANCEL);
    else if (do_discard)
        media_unsaved_dialog_close(MEDIA_UNSAVED_CHOICE_DISCARD);
    else if (do_overwrite)
        media_unsaved_dialog_close(MEDIA_UNSAVED_CHOICE_OVERWRITE);
    ImGui::EndPopup();
}


bool imgui_media_unsaved_dialog_pending(void)
{
    return s_pending;
}


#ifdef MZTEST_HEADLESS

const char *imgui_media_unsaved_dialog_discard_label(void)
{
    return s_test_discard_label.c_str();
}


void imgui_media_unsaved_dialog_test_pick(bool discard)
{
    s_test_pick = discard ? 2 : 1;
}


void imgui_media_unsaved_dialog_test_pick_overwrite(void)
{
    s_test_pick = 3;
}
#endif
