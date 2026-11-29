/**
 * @file   ImGuiCmt.hpp
 * @brief  Seznamy rychlostí kazety pro ImGui (MZ, ZX) a modální editor vlastních délek pulzů (Custom Tape Pulses).
 *
 * Seznamy rychlostí staví z UiCmt (popisky s jedinečným ID řádku pro
 * výběrové prvky ImGui). Editor pulzů je jeden pro celé UI; otevírá ho okno
 * Virtual CMT (výběr rychlosti, Set speed > Custom...) a kreslí se uvnitř
 * okna, které ho otevřelo (implementace ImGuiCmt.cpp).
 *
 * @par Vlákna
 * Jen UI vlákno, uvnitř snímku ImGui.
 */
#ifndef IMGUI_CMT_HPP
#define IMGUI_CMT_HPP

#include <vector>
#include <string>

#include "libs/cmtspeed/cmtspeed.h"
#include "cmt/cmtext_block.h"

#include "ui/cmt/UiCmt.hpp"

/**
 * @brief Stabilní ID popupu editoru vlastních pulzů (část za "###" se nepřekládá).
 *
 * OpenPopup() dostane jen toto ID, BeginPopupModal() přeložený titulek
 * a toto ID; obě volání tak dají totéž ID v každém jazyce.
 */
#define IMGUI_CMT_PULSES_POPUP_ID "###cmt_custom_tape_pulses"

/**
 * @brief Položka seznamu rychlostí pro ImGui.
 *
 * Invariant: label_txt = cmtspeed_txt + "##speed_row_<index>" (jedinečné ID řádku).
 */
typedef struct ImGuiCmtSpeedList_t
{
    en_CMTSPEED cmtspeed;     /**< rychlost */
    std::string cmtspeed_txt; /**< zobrazený text rychlosti */
    std::string label_txt;    /**< popisek s ID pro prvek ImGui */
} ImGuiCmtSpeedList_t;

/**
 * @brief Pomocné funkce ImGui pro kazetu (jen statické členy, instance nevznikají).
 */
class ImGuiCmt final
{
public:
    /// Zakázání vytváření instancí.
    ImGuiCmt() = delete;

    /// Zakázání kopírování a přiřazování.
    ImGuiCmt(const ImGuiCmt &) = delete;
    ImGuiCmt &operator=(const ImGuiCmt &) = delete;

    /**
     * @brief Seznam rychlostí pro MZ (sestaví se při prvním volání a pak se kopíruje).
     * @return Kopie seznamu.
     */
    static std::vector<ImGuiCmtSpeedList_t> getMzSpeedList(void);
    /**
     * @brief Seznam výchozích rychlostí pro MZ (sestaví se při prvním volání).
     * @return Kopie seznamu.
     */
    static std::vector<ImGuiCmtSpeedList_t> getMzSpeedListDefault(void);

    /**
     * @brief Seznam rychlostí pro ZX (sestaví se při prvním volání).
     * @return Kopie seznamu.
     */
    static std::vector<ImGuiCmtSpeedList_t> getZxSpeedList(void);

    /**
     * @brief Vyžádá otevření editoru vlastních délek pulzů.
     *
     * Editor je jeden pro celé UI; otevře se při nejbližším volání
     * drawPulsesEditor() se stejným scope (OpenPopup musí proběhnout ve
     * stejném ID stacku jako BeginPopupModal, proto se odkládá).
     *
     * @param scope Identifikace volajícího okna (statický řetězec).
     * @param owner Údaj volajícího vrácený po potvrzení (např. index bloku).
     * @param initial Počáteční délky pulzů (kopírují se; tlačítko Revert se
     *        k nim vrací).
     */
    static void openPulsesEditor(const char *scope, int owner, const st_MZTAPE_PULSES_LENGTH *initial);

    /**
     * @brief Vykreslí editor vlastních délek pulzů, pokud patří danému scope.
     *
     * Volá se každý snímek z okna, které editor otevírá (mimo combo a
     * tabulku). Formulář (ui_form_begin()): popisky čtyř délek vlevo, pole
     * vpravo, řádek Presets s předvolbami a Revert. Patička dialogu
     * (ui_dialog_footer_begin()): vlevo ekvivalentní rychlost (při neplatných
     * délkách chyba barvou UI_COL_RED_TEXT), vpravo Cancel a hlavní OK.
     * Neplatné délky (mimo rozsah mztape_pulses_set_us) nejde potvrdit.
     * Enter = OK (i při psaní do pole); Esc bez aktivního pole = Cancel; Esc
     * při psaní do pole jen vrátí hodnotu pole a pole opustí, editor zůstane
     * otevřený.
     *
     * Popup má stabilní ID IMGUI_CMT_PULSES_POPUP_ID (titulek se překládá,
     * ID ne), takže se po přepnutí jazyka nezavře ani nezmění uložený stav.
     *
     * @param scope Identifikace volajícího okna (stejný řetězec jako u open).
     * @param[out] owner Při potvrzení údaj z openPulsesEditor().
     * @param[out] result Při potvrzení nové délky pulzů.
     * @return true právě ve snímku, kdy uživatel potvrdil OK.
     */
    static bool drawPulsesEditor(const char *scope, int *owner, st_MZTAPE_PULSES_LENGTH *result);
};

#endif // IMGUI_CMT_HPP
