/**
 * @file main_window_focus.h
 * @brief Pravidlo, kdy hlavní okno emulátoru předává klávesy emulované klávesnici, a příznaky hlavního okna.
 *
 * Hlavní okno (main_window.cpp) nastaví podle něj MyImGui::MainWindowHasFocus
 * a obsluha událostí SDL (iface_sdl3_events.c) pak klávesy pošle
 * emulované klávesnici jen při MainWindowHasFocus nebo VkbdWindowHasFocus.
 * Je v hlavičce, aby testy oken (např. okna Virtual CMT) ověřily totéž
 * pravidlo, které používá aplikace. Když klávesy zadržuje overlay menu
 * (overlay/overlay.h), hlavní okno je nepředává bez ohledu na fokus
 * (main_window_keyboard_enabled()). Sdílená jsou i pravidla, kterými
 * hlavní okno overlay menu otevírá: klávesa F10 (main_window_overlay_open_key())
 * a levý Alt s levým tlačítkem myši (main_window_overlay_open_click()).
 * Je tu i jediné pravidlo, kdy smí ImGui přepínat okna klávesnicí
 * (Ctrl+Tab): main_window_nav_windowing_allowed() a
 * main_window_nav_windowing_set(), a pravidlo, kdy smí na klávesy reagovat
 * navigace ImGui (šipky, mezerník, Enter, Tab, PageUp / PageDown,
 * Home / End): main_window_nav_keyboard_allowed() a
 * main_window_nav_keyboard_set(). Žádost o fokus hlavního okna (od
 * emulátoru po startu a po rozběhnutí z debuggeru) se jen zapíše
 * (main_window_focus_request()) a vyřídí ji hlavní okno uvnitř snímku před
 * svým Begin (main_window_focus_request_apply()).
 *
 * Kdo klávesy dostává: při fokusu obrazu (hlavní okno nebo jeho potomek)
 * nebo okna virtuální klávesnice emulovaná klávesnice a žádné okno ImGui
 * (navigace vypnutá, přepínač oken také); globální zkratky emulátoru
 * (Alt+..., F10, F12, ...) obsluhuje hlavní okno. Při fokusu okna nástroje
 * nebo overlay menu klávesy patří ImGui (navigace zapnutá) a emulovaná
 * klávesnice nedostane nic. Popup otevřený z hlavního okna (klasické menu)
 * má navigaci zapnutou a emulovaná klávesnice nedostane nic, ani po zavření
 * popupu, dokud se nepustí všechny klávesy
 * (main_window_popup_blocks_keyboard()); globální zkratky a F10 při něm
 * fungují dál (main_window_keyboard_enabled() popup počítá k obrazu).
 */

#ifndef MAIN_WINDOW_FOCUS_H
#define MAIN_WINDOW_FOCUS_H

#include <stdint.h>
#include <string.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "emulator/replay.h"
#include "hw-generic/joy/joy.h"

/**
 * @brief Okenní příznaky hlavního okna emulátoru (obraz přes celou plochu hlavního viewportu, vzadu).
 *
 * Jediná definice pro main_window.cpp (ShowFullScreenImageEmulatorWindow())
 * a testy pravidla fokusu, které hlavní okno nahrazují (test_cmt_window.cpp):
 * na příznacích závisí, které okno fokus po kliknutí dostane
 * (ImGuiWindowFlags_NoBringToFrontOnFocus drží obraz za okny nástrojů),
 * takže test s vlastní kopií by po změně příznaků ověřoval jiné chování
 * než aplikace.
 */
static const ImGuiWindowFlags MAIN_WINDOW_FLAGS = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings
                                                  | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollbar
                                                  | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoCollapse;

/**
 * @brief Má emulovaná klávesnice dostávat klávesy?
 *
 * Ano, když má fokus hlavní okno emulátoru nebo jeho potomek, nebo okno
 * virtuální klávesnice (VKBD). Okno nástroje (Virtual CMT, debugger, ...)
 * s fokusem klávesy emulované klávesnici nepředá.
 *
 * @param vkbd_has_focus Fokus má okno virtuální klávesnice (MyImGui::VkbdWindowHasFocus).
 * @return true = předávat klávesy emulované klávesnici.
 * @pre UI vlákno, uvnitř Begin() / End() hlavního okna emulátoru (ImGui::IsWindowFocused()
 *      se ptá na právě kreslené okno).
 */
static inline bool main_window_keyboard_focus(bool vkbd_has_focus)
{
    return ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) || vkbd_has_focus;
}

/**
 * @brief Má emulovaná klávesnice dostávat klávesy, s ohledem na overlay menu?
 *
 * Jako main_window_keyboard_focus(), ale když klávesy zadržuje overlay
 * menu, vždy ne: overlay bere klávesy pro sebe (F10, Esc, číslice) a do
 * matice stroje nesmí prosáknout žádná, ani ve snímku otevření, kdy fokus
 * ještě drží hlavní okno, ani když se fokus do hlavního okna vrátí po
 * zavření dialogu, ani držená klávesa, která overlay zavřela.
 *
 * @param vkbd_has_focus Fokus má okno virtuální klávesnice (MyImGui::VkbdWindowHasFocus).
 * @param overlay_blocks Overlay menu klávesy zadržuje (imgui_overlay_blocks_keyboard()).
 * @return true = předávat klávesy emulované klávesnici.
 * @pre UI vlákno, uvnitř Begin() / End() hlavního okna emulátoru.
 */
static inline bool main_window_keyboard_enabled(bool vkbd_has_focus, bool overlay_blocks)
{
    return !overlay_blocks && main_window_keyboard_focus(vkbd_has_focus);
}

/**
 * @brief Je na hostitelské klávesnici stisknutá některá klávesa (podle ImGui)?
 *
 * Myš a gamepad se nepočítají.
 *
 * @return true = aspoň jedna klávesa je stisknutá; bez kontextu ImGui false.
 * @pre UI vlákno.
 */
static inline bool main_window_any_key_down(void)
{
    if (!ImGui::GetCurrentContext()) return false;
    for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_GamepadStart; k++)
        if (ImGui::IsKeyDown((ImGuiKey)k)) return true;
    return false;
}

/**
 * @brief Popup hlavního okna držel klávesy a emulovaná klávesnice čeká na jejich puštění.
 *
 * Mění ho jen main_window_popup_blocks_keyboard(). Jen vlákno UI, bez zámku.
 */
inline bool g_main_window_popup_wait_release = false;

/**
 * @brief Zadržuje klávesy popup otevřený z hlavního okna (klasické menu)?
 *
 * Ano, když má fokus popup z hierarchie hlavního okna (i jeho podnabídka),
 * a po jeho zavření ještě do puštění všech kláves: Enter nebo Esc, který
 * menu zavřel, by jinak došel do stroje opakováním při držení. Klávesy menu
 * (šipky, Enter, Esc, písmena) tak do matice stroje neprojdou.
 *
 * main_window_keyboard_enabled() popup počítá k hlavnímu oknu a zůstává
 * podmínkou pro F10 a globální zkratky, které při otevřeném menu fungují;
 * tahle funkce rozhoduje jen o matici stroje.
 *
 * @return true = klávesy do matice stroje nepředávat.
 * @pre UI vlákno, uvnitř Begin() / End() hlavního okna emulátoru; volat
 *      každý snímek (jinak se otevření menu nezaznamená).
 * @post g_main_window_popup_wait_release je true, právě když funkce vrátila true.
 */
static inline bool main_window_popup_blocks_keyboard(void)
{
    const bool popup_focused = main_window_keyboard_focus(false)
                               && !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows | ImGuiFocusedFlags_NoPopupHierarchy);
    g_main_window_popup_wait_release = popup_focused || (g_main_window_popup_wait_release && main_window_any_key_down());
    return g_main_window_popup_wait_release;
}

/**
 * @brief Smí ImGui přepínat okna klávesnicí (Ctrl+Tab, Ctrl+Shift+Tab)?
 *
 * Ne, když klávesy patří emulovanému stroji (fokus má hlavní okno nebo
 * okno virtuální klávesnice): Ctrl i Tab jsou klávesy stroje a přepínač
 * oken by fokus odnesl do okna nástroje, takže by klávesnice stroje přestala
 * dostávat klávesy, dokud uživatel neklikne do obrazu. Ne také, dokud klávesy
 * zadržuje overlay menu (Ctrl+Tab v něm přepíná taby). Při fokusu okna
 * nástroje ano: Ctrl+Tab přepíná mezi okny nástrojů a vrátí fokus i do
 * obrazu; odtud do okna nástroje vede jen myš nebo zkratka, která okno otevře.
 *
 * @param vkbd_has_focus Fokus má okno virtuální klávesnice (MyImGui::VkbdWindowHasFocus).
 * @param overlay_blocks Overlay menu klávesy zadržuje (imgui_overlay_blocks_keyboard()).
 * @return true = přepínač oken ImGui má být zapnutý.
 * @pre UI vlákno, uvnitř Begin() / End() hlavního okna emulátoru.
 */
static inline bool main_window_nav_windowing_allowed(bool vkbd_has_focus, bool overlay_blocks)
{
    return !overlay_blocks && !main_window_keyboard_focus(vkbd_has_focus);
}

/**
 * @brief Zapne nebo vypne přepínání oken ImGui klávesnicí (Ctrl+Tab, Ctrl+Shift+Tab).
 *
 * Jediné místo, které mění ConfigNavWindowingKeyNext a
 * ConfigNavWindowingKeyPrev kontextu ImGui. Hlavní okno ho volá každý snímek
 * s výsledkem main_window_nav_windowing_allowed(); overlay menu ho při
 * otevření jen vypne (aby vypnutí platilo hned od příštího snímku, i když
 * se otevřelo při fokusu okna nástroje) a zapnutí nechává na hlavním okně.
 * Zapnutí nastaví výchozí zkratky ImGui (na macOS se Super místo Ctrl,
 * podle io.ConfigMacOSXBehaviors); jiné hodnoty aplikace nepoužívá.
 * ImGui zkratky vyhodnocuje v NewFrame(), změna tedy platí od příštího snímku.
 *
 * @param enabled true = přepínač zapnout, false = vypnout.
 * @pre UI vlákno. Bez kontextu ImGui nedělá nic.
 * @post Zkratky přepínače oken v kontextu ImGui odpovídají @p enabled.
 */
static inline void main_window_nav_windowing_set(bool enabled)
{
    ImGuiContext *ctx = ImGui::GetCurrentContext();
    if (!ctx) return;
    if (enabled) {
        const ImGuiKeyChord mod = ctx->IO.ConfigMacOSXBehaviors ? ImGuiMod_Super : ImGuiMod_Ctrl;
        ctx->ConfigNavWindowingKeyNext = mod | ImGuiKey_Tab;
        ctx->ConfigNavWindowingKeyPrev = mod | ImGuiMod_Shift | ImGuiKey_Tab;
    } else {
        ctx->ConfigNavWindowingKeyNext = 0;
        ctx->ConfigNavWindowingKeyPrev = 0;
    }
}

/**
 * @brief Smí na klávesy reagovat navigace ImGui (šipky, mezerník, Enter, Tab, PageUp / PageDown, Home / End)?
 *
 * Ne, dokud klávesy dostává emulovaná klávesnice
 * (main_window_keyboard_enabled()) a fokus má přímo obraz (hlavní okno nebo
 * jeho potomek bez hierarchie popupů) nebo okno virtuální klávesnice: žádné
 * okno nesmí emulátoru klávesy brát. Navigace ImGui by jinak šipkou
 * zapnula kurzor navigace (g.NavCursorVisible) a mezerník nebo Enter by
 * aktivoval prvek s g.NavId, i když je to prvek jiného okna. Takové g.NavId
 * hlavní okno mělo do S46: když se fokus do hlavního okna přesunul mezi
 * snímky (ImGui::SetWindowFocus() v sdlapp_set_main_window_focus()) v době,
 * kdy ImGui ještě vybíralo výchozí prvek nově otevřeného okna nástroje,
 * zapsal se výsledek výběru (např. tabulka bloků okna Virtual CMT) hlavnímu
 * oknu (S41, doloženo ve skutečném okně). Od S46 se žádost vyřizuje uvnitř
 * snímku (main_window_focus_request_apply()) a pojistka zůstává pro
 * případ, že se cizí g.NavId do hlavního okna dostane jinou cestou.
 *
 * Ano při fokusu okna nástroje (jeho navigace klávesnicí funguje jako
 * dosud), overlay menu (klávesy zadržuje, main_window_keyboard_enabled()
 * je false) a popupu otevřeného z hlavního okna (klasické menu se ovládá
 * šipkami jako dřív).
 *
 * @param vkbd_has_focus Fokus má okno virtuální klávesnice (MyImGui::VkbdWindowHasFocus).
 * @param overlay_blocks Overlay menu klávesy zadržuje (imgui_overlay_blocks_keyboard()).
 * @return true = navigace ImGui klávesnicí má být zapnutá.
 * @pre UI vlákno, uvnitř Begin() / End() hlavního okna emulátoru.
 */
static inline bool main_window_nav_keyboard_allowed(bool vkbd_has_focus, bool overlay_blocks)
{
    if (!main_window_keyboard_enabled(vkbd_has_focus, overlay_blocks)) return true;
    if (vkbd_has_focus) return false;
    /* fokus má popup otevřený z hlavního okna (patří do jeho hierarchie popupů), ne obraz sám */
    return !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows | ImGuiFocusedFlags_NoPopupHierarchy);
}

/**
 * @brief Zapne nebo vypne navigaci ImGui klávesnicí (šipky, mezerník, Enter, Tab, PageUp / PageDown, Home / End).
 *
 * Jediné místo, které za běhu mění ImGuiConfigFlags_NavEnableKeyboard
 * a ConfigNavEnableTabbing kontextu ImGui (Tab ImGui obsluhuje
 * i bez ImGuiConfigFlags_NavEnableKeyboard, imgui.cpp
 * NavUpdateCreateTabbingRequest()). Hlavní okno ho volá každý snímek
 * s výsledkem main_window_nav_keyboard_allowed(); overlay menu ho při
 * otevření zapne (aby jeho klávesy platily hned od příštího snímku, i když
 * hlavní okno v témže snímku navigaci vypnulo). Vypnutí zároveň skryje
 * kurzor navigace (ImGui::SetNavCursorVisible(false)): ten se kreslí podle
 * g.NavCursorVisible bez ohledu na příznak navigace, takže kurzor
 * zapnutý dřív (např. přepínačem oken) by jinak zůstal vidět.
 * ImGui navigaci vyhodnocuje v NewFrame() (NavUpdate()), změna příznaků
 * tedy platí od příštího snímku.
 *
 * @param enabled true = navigaci klávesnicí zapnout (výchozí stav aplikace, myimgui.cpp), false = vypnout.
 * @pre UI vlákno. Bez kontextu ImGui nedělá nic.
 * @post Příznak ImGuiConfigFlags_NavEnableKeyboard a ConfigNavEnableTabbing odpovídají @p enabled;
 *       při false je g.NavCursorVisible false (pokud není zapnuté io.ConfigNavCursorVisibleAlways).
 */
static inline void main_window_nav_keyboard_set(bool enabled)
{
    ImGuiContext *ctx = ImGui::GetCurrentContext();
    if (!ctx) return;
    if (enabled) {
        ctx->IO.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        ctx->ConfigNavEnableTabbing = true;
    } else {
        ctx->IO.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
        ctx->ConfigNavEnableTabbing = false;
        ImGui::SetNavCursorVisible(false);
    }
}

/**
 * @brief Čekající žádost o fokus hlavního okna (main_window_focus_request()); vyřídí ji main_window_focus_request_apply().
 *
 * Jedna proměnná pro všechny překladové jednotky (inline proměnná C++17):
 * žádost zapisuje sdlapp_imgui_video.cpp, vyřizuje main_window.cpp a testy.
 * Jen vlákno UI, bez zámku.
 */
inline bool g_main_window_focus_request = false;

/**
 * @brief Zapíše žádost o fokus hlavního okna; vyřídí ji hlavní okno v nejbližším snímku před svým Begin.
 *
 * Pro žádosti, které přicházejí mimo snímek ImGui nebo v něm před hlavním
 * oknem: obsluha žádosti emulátoru (sdlapp_set_main_window_focus(), po
 * startu vlákna emulátoru a po rozběhnutí z debuggeru) a odložené zvednutí
 * okna po startu (video_sdlapp_imgui_render_cb()). Dřív obě volala přímo
 * ImGui::SetWindowFocus("##MainEmulatorWindow"); mimo snímek to hlavnímu
 * oknu nechávalo cizí g.NavId (viz main_window_focus_request_apply()).
 * Opakovaná žádost před vyřízením je jedna žádost.
 *
 * @pre Vlákno UI (zprávy SDL obsluhuje hlavní smyčka sdlapp na vlákně UI).
 *      Kontext ImGui není potřeba.
 * @post g_main_window_focus_request je true.
 */
static inline void main_window_focus_request(void)
{
    g_main_window_focus_request = true;
}

/**
 * @brief Vyřídí čekající žádost o fokus hlavního okna: ImGui::SetNextWindowFocus() pro nejbližší Begin.
 *
 * Volá ji hlavní okno (ShowFullScreenImageEmulatorWindow()) každý snímek
 * těsně před ImGui::Begin("##MainEmulatorWindow"); testy, které hlavní okno
 * nahrazují, totéž. ImGui pak fokus přesune uvnitř Begin (příznak
 * ImGuiNextWindowDataFlags_HasFocus -> FocusWindow(), imgui.cpp Begin())
 * a g.NavId nastaví na NavLastIds[0] hlavního okna, tedy na jeho vlastní
 * prvek nebo 0 (FocusWindow(), "Restore NavId").
 *
 * Proč ne ImGui::SetWindowFocus() mimo snímek (S41, S46): SetNavWindow()
 * zruší jen čekající požadavek výchozího výběru (g.NavInitRequest), ne jeho
 * hotový výsledek (g.NavInitResult), a NavUpdate() v dalším NewFrame()
 * výsledek zapíše oknu, které je právě g.NavWindow
 * (NavInitRequestApplyResult() -> SetNavID() -> NavLastIds[0]). Otevřelo-li
 * se v minulém snímku okno nástroje s fokusem, dostalo hlavní okno ID jeho
 * prvku. Uvnitř snímku před Begin hlavního okna je výsledek minulého snímku
 * už zapsaný oknu, které ho vybíralo, a v tomto snímku zatím žádné okno
 * výběr nezačalo (hlavní okno kreslí snímek jako první, imgui_main_window();
 * před ním je jen implicitní okno Debug##Default, které otevírá NewFrame()).
 *
 * Fokus hlavního okna zavře popupy nad ním (FocusWindow() ->
 * ClosePopupsOverWindow()) stejně jako dřívější ImGui::SetWindowFocus().
 * Otevře-li se v témže snímku za hlavním oknem okno nástroje s
 * SetNextWindowFocus(), fokus dostane ono (pořadí Begin), stejně jako dřív
 * při žádosti mezi snímky před jeho otevřením.
 *
 * @return true = žádost čekala a SetNextWindowFocus() se zavolal.
 * @pre Vlákno UI, uvnitř snímku ImGui (mezi NewFrame() a Render()), těsně
 *      před ImGui::Begin() hlavního okna, které je první okno kreslené
 *      snímkem; mezi tímto voláním a Begin hlavního okna žádné jiné Begin.
 * @post g_main_window_focus_request je false.
 */
static inline bool main_window_focus_request_apply(void)
{
    if (!g_main_window_focus_request) return false;
    g_main_window_focus_request = false;
    ImGui::SetNextWindowFocus();
    return true;
}

/**
 * @brief Byla právě stisknuta klávesa, která z hlavního okna otevírá overlay menu?
 *
 * F10 bez Shift, Ctrl, Alt a Super, bez opakování při držení. Pravidlo se
 * záměrně vyhodnocuje jen ve větvi hlavního okna (MyImGui::MainWindowHasFocus),
 * ne v imgui_global_shortcuts(): ty volá při svém fokusu i okno debuggeru
 * (kde je F10 obvyklá klávesa pro krok přes instrukci) a okno nástroje
 * (ui_window_end()), kde overlay otevírat nesmí.
 * Zavření overlaye klávesou F10 obsluhuje overlay sám.
 *
 * @return true = otevřít overlay menu.
 * @pre UI vlákno, mezi ImGui::NewFrame() a ImGui::Render(). Volající ověřil,
 *      že klávesy patří hlavnímu oknu (main_window_keyboard_enabled()).
 */
static inline bool main_window_overlay_open_key(void)
{
    const ImGuiIO &io = ImGui::GetIO();
    return !io.KeyShift && !io.KeyCtrl && !io.KeyAlt && !io.KeySuper && ImGui::IsKeyPressed(ImGuiKey_F10, false);
}

/**
 * @brief Bylo právě stisknuto levé tlačítko myši s levým Alt (otevření overlay menu myší)?
 *
 * Platí jen levý Alt: pravý Alt (AltGr) slouží na řadě rozložení klávesnice
 * k psaní znaků a overlay otevírat nesmí.
 *
 * @return true = otevřít overlay menu.
 * @pre UI vlákno, uvnitř Begin() / End() hlavního okna emulátoru; zda je
 *      myš nad obrazem, ověřuje volající (ImGui::IsWindowHovered()).
 */
static inline bool main_window_overlay_open_click(void)
{
    return ImGui::IsMouseClicked(ImGuiMouseButton_Left) && ImGui::IsKeyDown(ImGuiKey_LeftAlt);
}

/**
 * @brief Pošle emulované klávesnici klidovou matici (žádná klávesa není stisknutá).
 *
 * Volá hlavní okno při ztrátě fokusu a při otevření klasického menu
 * a overlay menu při otevření, aby
 * v emulovaném stroji nezůstala "držená" klávesa. Do klidu uvede i joystick
 * emulovaný na numerické klávesnici (joy_num_keypad_dev()): jeho stav jde
 * stejným skenem a bez toho by směr držený při otevření overlaye nebo při
 * ztrátě fokusu zůstal ve stroji stisknutý. Jde přes záznam vstupů
 * (replay_host_keyboard_submit()): matici stroje zapíše emu vlákno na
 * hranici snímku nebo v paused smyčce, při záznamu se klidová matice
 * převezme na hranici snímku, při přehrávání se zahodí.
 *
 * @pre UI vlákno.
 * @post Čekající sken klávesnice hostitele je klidová matice a klidový
 *       stav joysticku z numerické klávesnice (je-li některý port toho typu).
 */
static inline void main_window_keyboard_release(void)
{
    uint8_t idle_matrix[10];
    memset(idle_matrix, 0xff, sizeof(idle_matrix));
    replay_host_keyboard_submit(idle_matrix, joy_num_keypad_dev(), 0xff);
}

#endif /* MAIN_WINDOW_FOCUS_H */
