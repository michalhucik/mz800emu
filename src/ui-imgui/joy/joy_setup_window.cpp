/**
 * @file   joy_setup_window.cpp
 * @brief  Okno Joystick Setup: nastavení dvou portů joysticku.
 *
 * Formulář ze sdílených prvků (ui_form.h, ui_widgets.h):
 * - horní řádek: zaškrtávátko inicializace joystickového subsystému SDL
 *   a tlačítko nového prohledání zařízení (obojí působí hned);
 * - záložky Joystick 1 a Joystick 2: čím je port ovládán (nic, numerická
 *   klávesnice, skutečné zařízení) a podle toho mapování os a tlačítek;
 * - oddíl Live Status se stavem směrů a tlačítek portu;
 * - patička Cancel, Apply, OK.
 *
 * Okno upravuje pracovní kopii nastavení (s_state); do emulátoru ji zapíše
 * OK (a okno zavře) nebo Apply (okno zůstane). Cancel, Esc a křížek okno
 * zavřou bez zápisu; změny už použité tlačítkem Apply se nevracejí.
 * Přepnutí záložky nic neukládá.
 */

#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_window.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "main.h"
#include <math.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <glib.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/auto_layout.h"

// Lokalizace
#include "i18n.h"

#if HAVE_JOY
#include "iface/iface_joy.h"
#include "hw-generic/joy/joy.h"
#include "hw-generic/joy/joy_request.h"
#include "emulator/replay.h"
#endif

extern "C"
{
    void imgui_joy_setup_window(bool *p_open);
}

#if HAVE_JOY

/** @brief Výchozí šířka okna v logických px (delší překlad nebo jméno zařízení ji zvětší). */
#define JOY_SETUP_WIN_W 560.0f
/** @brief Odhad výšky okna v logických px pro první umístění (okno má velikost podle obsahu). */
#define JOY_SETUP_WIN_H 300.0f
/** @brief Největší hodnota mrtvé zóny osy (rozsah osy SDL je -32768 až 32767). */
#define JOY_SETUP_DEADZONE_MAX 32000
/** @brief Největší číslo osy nebo tlačítka, když zařízení jejich počet nehlásí. */
#define JOY_SETUP_INDEX_MAX 255
/** @brief Výška buňky mřížky kláves numerické klávesnice v logických px. */
#define JOY_SETUP_KEY_CELL_H 24.0f
/** @brief Mezera mezi buňkami mřížky kláves a mezi ukazateli stavu v logických px. */
#define JOY_SETUP_CELL_GAP 12.0f
/** @brief Mezera mezi šipkou a klávesovým štítkem v buňce v logických px. */
#define JOY_SETUP_ICON_GAP 4.0f

/** @brief Názvy tlačítek gamepadu pro roletu (pořadí jako gamepad_button_values). */
static const char *gamepad_button_names[] = {
    "A (South)",
    "B (East)",
    "X (West)",
    "Y (North)",
    "Back",
    "Guide",
    "Start",
    "Left Stick",
    "Right Stick",
    "Left Shoulder",
    "Right Shoulder",
};
/** @brief Hodnoty SDL_GamepadButton k položkám gamepad_button_names. */
static const int gamepad_button_values[] = {
    SDL_GAMEPAD_BUTTON_SOUTH,
    SDL_GAMEPAD_BUTTON_EAST,
    SDL_GAMEPAD_BUTTON_WEST,
    SDL_GAMEPAD_BUTTON_NORTH,
    SDL_GAMEPAD_BUTTON_BACK,
    SDL_GAMEPAD_BUTTON_GUIDE,
    SDL_GAMEPAD_BUTTON_START,
    SDL_GAMEPAD_BUTTON_LEFT_STICK,
    SDL_GAMEPAD_BUTTON_RIGHT_STICK,
    SDL_GAMEPAD_BUTTON_LEFT_SHOULDER,
    SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,
};
/** @brief Počet položek gamepad_button_values. */
static const int gamepad_button_count = sizeof(gamepad_button_values) / sizeof(gamepad_button_values[0]);

/**
 * @brief Rozepsané nastavení jednoho portu joysticku.
 *
 * Invariant: při `type == JOY_TYPE_JOYSTICK` a `selected_device_idx >= 0`
 * je `sysdevice` kopií zvoleného zařízení ze seznamu dostupných.
 */
struct JoyDeviceUI
{
    en_JOY_TYPE type;                  /**< čím je port ovládán */
    int selected_device_idx;           /**< index do seznamu dostupných zařízení; -1 = žádné */
    st_IFACE_JOY_PARAMS params;        /**< mapování os a tlačítek */
    st_IFACE_JOY_SYSDEVICE sysdevice;  /**< zvolené zařízení (kopie) */
};

/**
 * @brief Rozepsané nastavení celého okna (pracovní kopie; zapisuje ji apply_changes()).
 */
struct JoySetupState
{
    bool initialized;                  /**< kopie je načtená z emulátoru (do zavření okna) */
    bool startup_joy_subsystem;        /**< inicializovat joystickový subsystém SDL při startu */
    JoyDeviceUI dev[JOY_DEVID_COUNT];  /**< porty */
};

/** @brief Pracovní kopie nastavení. */
static JoySetupState s_state = {0};

/** @brief Indexy popisků řádků formuláře (pořadí pole labels v imgui_joy_setup_window()). */
enum en_JOY_LABEL {
    JOY_L_CONTROLLED, /**< Controlled by */
    JOY_L_DEVICE,     /**< Device */
    JOY_L_TYPE,       /**< Type */
    JOY_L_DIRECTIONS, /**< Directions */
    JOY_L_DEADZONE,   /**< Deadzone */
    JOY_L_TRIG1,      /**< Trigger 1 */
    JOY_L_TRIG2,      /**< Trigger 2 */
    JOY_L_XAXIS,      /**< X Axis */
    JOY_L_YAXIS,      /**< Y Axis */
    JOY_L_COUNT       /**< Počet popisků. */
};

/**
 * @brief Najde index tlačítka gamepadu v poli gamepad_button_values.
 * @param button_value Hodnota SDL_GamepadButton.
 * @return Index; 0 (A / South) pro hodnotu mimo seznam.
 */
static int find_gamepad_button_index(int button_value)
{
    for (int i = 0; i < gamepad_button_count; i++)
    {
        if (gamepad_button_values[i] == button_value)
            return i;
    }
    return 0; /* vychozi: A (South) */
}

/**
 * @brief Načte pracovní kopii z aktuálního nastavení emulátoru.
 * @post s_state.initialized je true.
 */
static void init_state_from_current(void)
{
    s_state.startup_joy_subsystem = g_iface_joy.startup_joy_subsystem;

    for (int i = 0; i < JOY_DEVID_COUNT; i++)
    {
        s_state.dev[i].type = g_joy.dev[i].type;
        s_state.dev[i].params = g_iface_joy.dev[i].params;
        s_state.dev[i].sysdevice = g_iface_joy.dev[i].sysdevice;
        s_state.dev[i].selected_device_idx = -1;

        /* Zkusime najit odpovidajici zarizeni v seznamu dostupnych */
        if (g_joy.dev[i].type == JOY_TYPE_JOYSTICK)
        {
            for (int j = 0; j < g_iface_joy.available_count; j++)
            {
                if (g_iface_joy.available[j].instance_id == g_iface_joy.dev[i].sysdevice.instance_id)
                {
                    s_state.dev[i].selected_device_idx = j;
                    break;
                }
            }
        }
    }

    s_state.initialized = true;
}

/**
 * @brief Zapíše pracovní kopii do emulátoru.
 *
 * Typ zařízení změní emu vlákno (joy_request_set_type()). Zařízení SDL
 * otevírá a zavírá UI vlákno pod zámkem iface_joy. Při záznamu nebo
 * přehrávání vstupů změnu typu emu vlákno odmítne (s hlášením), proto se
 * pak zařízení toho portu nemění; výběr zařízení a mapování při stejném
 * typu se použije (stav joysticku záznam vzorkuje sám).
 */
static void apply_changes(void)
{
    g_iface_joy.startup_joy_subsystem = s_state.startup_joy_subsystem;

    for (int i = 0; i < JOY_DEVID_COUNT; i++)
    {
        en_JOY_DEVID devid = (en_JOY_DEVID)i;
        en_JOY_TYPE new_type = s_state.dev[i].type;
        en_JOY_TYPE old_type = g_joy.dev[i].type;

        /* Zmena typu */
        if (new_type != old_type)
        {
            joy_request_set_type(devid, new_type);
        }
        if ((new_type != old_type) && replay_is_active())
        {
            continue;
        }

        if (new_type == JOY_TYPE_JOYSTICK)
        {
            /* Otevrit zarizeni pokud se zmenilo */
            int idx = s_state.dev[i].selected_device_idx;
            if (idx >= 0 && idx < g_iface_joy.available_count)
            {
                iface_joy_open_sysdevice(devid, &g_iface_joy.available[idx]);
                iface_joy_set_params(devid, &s_state.dev[i].params);
            }
        }
        else if (old_type == JOY_TYPE_JOYSTICK)
        {
            /* Uzavrit zarizeni pokud se typ zmenil z JOYSTICK */
            iface_joy_close_device(devid);
        }
    }
}

/**
 * @brief Text ve sloupci prvků řádku formuláře (jen ke čtení), zalomený na šířku sloupce.
 * @param text Text.
 * @pre Hned po ui_form_row().
 */
static void joy_form_text(const char *text)
{
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ui_form_control_width());
    ImGui::TextUnformatted(text ? text : "");
    ImGui::PopTextWrapPos();
}

/**
 * @brief Řádky mapování numerické klávesnice: mřížka kláves směrů a klávesy obou tlačítek.
 *
 * Mapování je pevné (jen ukázka): 7 8 9 / 4 6 / 1 2 3 jsou směry podle
 * polohy klávesy, 5 je tlačítko 1 a 0 tlačítko 2.
 *
 * @param labels Přeložené popisky řádků (JOY_L_COUNT položek).
 * @pre Uvnitř otevřeného formuláře.
 */
static void DrawNumpadMapping(const char *const *labels)
{
    /** Klávesa a šipka směru jedné buňky mřížky; NULL = prázdná buňka. */
    static const struct {
        const char *key;
        const char *icon;
    } cells[3][3] = {
        { { "7", ICON_LC_ARROW_UP_LEFT }, { "8", ICON_LC_ARROW_UP }, { "9", ICON_LC_ARROW_UP_RIGHT } },
        { { "4", ICON_LC_ARROW_LEFT }, { NULL, NULL }, { "6", ICON_LC_ARROW_RIGHT } },
        { { "1", ICON_LC_ARROW_DOWN_LEFT }, { "2", ICON_LC_ARROW_DOWN }, { "3", ICON_LC_ARROW_DOWN_RIGHT } },
    };

    ui_form_row(labels[JOY_L_DIRECTIONS]);
    {
        ImGuiWindow *window = ImGui::GetCurrentWindow();
        const float is = ui_px(UI_ICON_SIZE);
        const float cell_h = ui_px(JOY_SETUP_KEY_CELL_H);
        const float cell_w = is + ui_px(JOY_SETUP_ICON_GAP) + cell_h + ui_px(JOY_SETUP_CELL_GAP);
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImU32 icon_col = ui_col(UI_COL_TEXT_SECONDARY);
        ImGui::BeginGroup();
        for (int r = 0; r < 3; r++)
        {
            for (int c = 0; c < 3; c++)
            {
                if (!cells[r][c].key) continue;
                const ImVec2 p(origin.x + cell_w * (float)c, origin.y + cell_h * (float)r);
                ui_draw_icon(window->DrawList, ImVec2(p.x, floorf(p.y + (cell_h - is) * 0.5f)), is, cells[r][c].icon, icon_col);
                /* štítek se svisle středí na řádek textu: řádek buňky začíná její horní hranou */
                window->DC.CursorPos = ImVec2(p.x + is + ui_px(JOY_SETUP_ICON_GAP), floorf(p.y + (cell_h - ImGui::GetFontSize()) * 0.5f));
                window->DC.CurrLineTextBaseOffset = 0.0f;
                ui_keycap(cells[r][c].key);
            }
        }
        window->DC.CursorPos = origin;
        ImGui::Dummy(ImVec2(3.0f * cell_w - ui_px(JOY_SETUP_CELL_GAP), 3.0f * cell_h));
        ImGui::EndGroup();
    }

    ui_form_row(labels[JOY_L_TRIG1]);
    ui_keycap("5");
    ui_form_row(labels[JOY_L_TRIG2]);
    ui_keycap("0");
}

/**
 * @brief Řádky nastavení gamepadu (standardní mapování SDL): směry, mrtvá zóna a obě tlačítka.
 *
 * Mrtvá zóna platí jen pro směry z páčky; při směrech z D-padu je řádek
 * zakázaný.
 *
 * @param joyui  Rozepsané nastavení portu.
 * @param labels Přeložené popisky řádků (JOY_L_COUNT položek).
 * @pre Uvnitř otevřeného formuláře.
 */
static void DrawGamepadConfig(JoyDeviceUI *joyui, const char *const *labels)
{
    st_IFACE_JOY_PARAMS *p = &joyui->params;

    ui_form_row(labels[JOY_L_DEVICE]);
    joy_form_text(joyui->sysdevice.name);
    ui_form_row(labels[JOY_L_TYPE]);
    joy_form_text(_("Gamepad (standard mapping)"));

    /* Smerovy vstup: Left Stick / D-Pad */
    const char *dir_items[] = {_("Left Stick"), _("D-Pad")};
    int dir_idx = p->use_dpad ? 1 : 0;
    ui_form_row(labels[JOY_L_DIRECTIONS]);
    if (ui_combo("##joy_directions", &dir_idx, dir_items, 2))
    {
        p->use_dpad = (dir_idx == 1);
    }

    /* Deadzone (pouze pro stick mod) */
    ui_form_disabled_begin(p->use_dpad);
    int dz = (int)p->deadzone;
    ui_form_row(labels[JOY_L_DEADZONE]);
    if (ui_slider_int("##joy_deadzone", &dz, 0, JOY_SETUP_DEADZONE_MAX))
    {
        p->deadzone = (Sint16)dz;
    }
    ui_form_disabled_end();

    /* Trigger 1 */
    int trig1_idx = find_gamepad_button_index(p->gamepad_trig1);
    ui_form_row(labels[JOY_L_TRIG1]);
    if (ui_combo("##joy_trig1", &trig1_idx, gamepad_button_names, gamepad_button_count))
    {
        p->gamepad_trig1 = gamepad_button_values[trig1_idx];
    }

    /* Trigger 2 */
    int trig2_idx = find_gamepad_button_index(p->gamepad_trig2);
    ui_form_row(labels[JOY_L_TRIG2]);
    if (ui_combo("##joy_trig2", &trig2_idx, gamepad_button_names, gamepad_button_count))
    {
        p->gamepad_trig2 = gamepad_button_values[trig2_idx];
    }
}

/**
 * @brief Číselné pole indexu osy nebo tlačítka obecného joysticku.
 * @param id    ID prvku.
 * @param value Index (vstup/výstup); drží se v rozsahu 0 až count - 1 (při count 0 jen nezáporný).
 * @param count Počet os nebo tlačítek zařízení.
 */
static void joy_index_stepper(const char *id, int *value, int count)
{
    ui_stepper_int(id, value, 0, (count > 0) ? count - 1 : JOY_SETUP_INDEX_MAX, 1, NULL);
    if (*value < 0) *value = 0;
    if (*value >= count && count > 0) *value = count - 1;
}

/**
 * @brief Řádky nastavení obecného joysticku: čísla os s obrácením, mrtvá zóna a čísla tlačítek.
 * @param joyui  Rozepsané nastavení portu.
 * @param labels Přeložené popisky řádků (JOY_L_COUNT položek).
 * @pre Uvnitř otevřeného formuláře.
 */
static void DrawRawJoystickConfig(JoyDeviceUI *joyui, const char *const *labels)
{
    st_IFACE_JOY_PARAMS *p = &joyui->params;
    const float gap = ui_px(UI_GROUP_GAP);

    ui_form_row(labels[JOY_L_DEVICE]);
    joy_form_text(joyui->sysdevice.name);
    {
        char info[128];
        g_snprintf(info, sizeof(info), "%s: %d, %s: %d",
                   _("Axes"), joyui->sysdevice.axes,
                   _("Buttons"), joyui->sysdevice.buttons);
        ui_form_hint(info);
    }

    /* X axis */
    ui_form_row(labels[JOY_L_XAXIS]);
    joy_index_stepper("joy_x_axis", &p->x_axis, joyui->sysdevice.axes);
    ImGui::SameLine(0.0f, gap);
    {
        char label[256];
        snprintf(label, sizeof(label), "%s##invert_x", _("Invert"));
        ui_checkbox(label, &p->x_invert);
    }

    /* Y axis */
    ui_form_row(labels[JOY_L_YAXIS]);
    joy_index_stepper("joy_y_axis", &p->y_axis, joyui->sysdevice.axes);
    ImGui::SameLine(0.0f, gap);
    {
        char label[256];
        snprintf(label, sizeof(label), "%s##invert_y", _("Invert"));
        ui_checkbox(label, &p->y_invert);
    }

    /* Deadzone */
    int dz = (int)p->deadzone;
    ui_form_row(labels[JOY_L_DEADZONE]);
    if (ui_slider_int("##joy_deadzone", &dz, 0, JOY_SETUP_DEADZONE_MAX))
    {
        p->deadzone = (Sint16)dz;
    }

    /* Trigger 1 button */
    ui_form_row(labels[JOY_L_TRIG1]);
    joy_index_stepper("joy_trig1", &p->trig1_button, joyui->sysdevice.buttons);

    /* Trigger 2 button */
    ui_form_row(labels[JOY_L_TRIG2]);
    joy_index_stepper("joy_trig2", &p->trig2_button, joyui->sysdevice.buttons);
}

/**
 * @brief Oddíl Live Status: okamžitý stav směrů a tlačítek portu.
 *
 * Pro numerickou klávesnici čte stav portu z emulátoru, pro skutečné
 * zařízení ho čte ze zařízení (iface_joy_scan()); pro port bez ovládání se
 * oddíl nekreslí. Ve skrytém (jen měřeném) těle záložky se zařízení nečte.
 * Aktivní směr nebo tlačítko má barvu UI_COL_GREEN_TEXT, neaktivní
 * UI_COL_MUTED.
 *
 * @param devid  Port joysticku.
 * @param type   Čím je port v rozepsaném nastavení ovládán.
 * @param labels Přeložené popisky řádků (JOY_L_COUNT položek).
 * @pre Uvnitř otevřeného formuláře.
 */
static void DrawLiveStatus(en_JOY_DEVID devid, en_JOY_TYPE type, const char *const *labels)
{
    uint8_t state = 0xff;

    if (type == JOY_TYPE_NUM_KEYPAD)
    {
        state = g_joy.dev[devid].state;
    }
    else if (type == JOY_TYPE_JOYSTICK)
    {
        if (!ui_tabs_body_hidden()) state = iface_joy_scan(devid);
    }
    else
    {
        return;
    }

    ui_form_section(_("Live Status"));

    /* Smerove indikatory (aktivní v 0) */
    const struct {
        const char *icon; /**< šipka směru; NULL = text */
        const char *text; /**< text tlačítka */
        bool on;          /**< směr nebo tlačítko je aktivní */
    } leds[] = {
        { ICON_LC_ARROW_UP, NULL, !(state & (1 << JOY_STATEBIT_UP)) },
        { ICON_LC_ARROW_DOWN, NULL, !(state & (1 << JOY_STATEBIT_DOWN)) },
        { ICON_LC_ARROW_LEFT, NULL, !(state & (1 << JOY_STATEBIT_LEFT)) },
        { ICON_LC_ARROW_RIGHT, NULL, !(state & (1 << JOY_STATEBIT_RIGHT)) },
        { NULL, "T1", !(state & (1 << JOY_STATEBIT_TRIG1)) },
        { NULL, "T2", !(state & (1 << JOY_STATEBIT_TRIG2)) },
    };

    ui_form_row(labels[JOY_L_DIRECTIONS]);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float h = ui_px(UI_CONTROL_H);
    const float is = ui_px(UI_ICON_SIZE);
    const float gap = ui_px(JOY_SETUP_CELL_GAP);
    float x = origin.x;
    for (size_t i = 0; i < G_N_ELEMENTS(leds); i++)
    {
        const ImU32 col = ui_col(leds[i].on ? UI_COL_GREEN_TEXT : UI_COL_MUTED);
        if (leds[i].icon)
        {
            ui_draw_icon(dl, ImVec2(x, floorf(origin.y + (h - is) * 0.5f)), is, leds[i].icon, col);
            x += is + gap;
        }
        else
        {
            /* tlačítka odsadit od směrů */
            if (i > 0 && leds[i - 1].icon) x += gap;
            const ImVec2 ts = ImGui::CalcTextSize(leds[i].text);
            dl->AddText(ImVec2(floorf(x), floorf(origin.y + (h - ts.y) * 0.5f)), col, leds[i].text);
            x += ceilf(ts.x) + gap;
        }
    }
    ImGui::Dummy(ImVec2(x - gap - origin.x, h));
}

/**
 * @brief Sestaví položky rolety "Controlled by": nic, numerická klávesnice a dostupná zařízení.
 * @param[out] items Texty položek.
 * @param[out] ptrs  Ukazatele na texty položek.
 * @return Počet položek.
 */
static int joy_type_items(char items[IFACE_JOY_MAX_SYSDEVICES + 2][160], const char *ptrs[IFACE_JOY_MAX_SYSDEVICES + 2])
{
    int count = 2;
    g_snprintf(items[0], 160, "%s", _("None"));
    g_snprintf(items[1], 160, "%s", _("Emulated on numeric keypad"));
    ptrs[0] = items[0];
    ptrs[1] = items[1];

    for (int i = 0; i < g_iface_joy.available_count; i++)
    {
        st_IFACE_JOY_SYSDEVICE *sd = &g_iface_joy.available[i];
        if (sd->is_gamepad)
            g_snprintf(items[2 + i], 160, "%s (Gamepad)", sd->name);
        else
            g_snprintf(items[2 + i], 160, "%s", sd->name);
        ptrs[2 + i] = items[2 + i];
        count++;
    }
    return count;
}

/**
 * @brief Výška těla záložky portu, kterou potřebuje nejvyšší podoba obsahu, jež jde právě zvolit.
 *
 * Bez dostupného zařízení je to podoba pro numerickou klávesnici, se
 * zařízením podoba obecného joysticku (vyšší než gamepad). Tělo má aspoň
 * tuto výšku ve všech podobách, takže okno při změně volby "Controlled by"
 * nemění výšku a patička se nehýbe.
 *
 * @return Výška v pixelech (součet řádků, mezer a oddílu Live Status z tokenů).
 * @pre Uvnitř snímku ImGui; platné je základní písmo UI.
 */
static float joy_tab_min_height(void)
{
    const float row = ui_px(UI_CONTROL_H);
    const float gap = ui_px(UI_ROW_GAP);
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    const float small = ceilf(ImGui::GetFontSize());
    ImGui::PopFont();
    /* oddíl Live Status: mezera, nadpis, mezera a jeden řádek */
    const float live = ui_px(UI_GROUP_GAP) + small + gap + row;
    /* numerická klávesnice: Controlled by, mřížka kláves, Trigger 1, Trigger 2 */
    float h = 3.0f * row + 3.0f * ui_px(JOY_SETUP_KEY_CELL_H) + 3.0f * gap + live;
    if (g_iface_joy.available_count > 0)
    {
        /* obecný joystick: sedm řádků a nápověda pod jménem zařízení */
        const float raw = 7.0f * row + 6.0f * gap + ui_px(UI_FORM_HINT_GAP) + small + live;
        if (raw > h) h = raw;
    }
    return h;
}

/**
 * @brief Tělo záložky jednoho portu: výběr ovládání, mapování podle něj a oddíl Live Status.
 *
 * Tělo má ve všech podobách aspoň výšku joy_tab_min_height().
 *
 * @param devid  Port joysticku.
 * @param labels Přeložené popisky řádků (JOY_L_COUNT položek).
 * @pre Uvnitř ui_tabs_body_begin() / ui_tabs_body_end().
 */
static void DrawJoystickTab(en_JOY_DEVID devid, const char *const *labels)
{
    JoyDeviceUI *joyui = &s_state.dev[devid];
    const ImVec2 body_pos = ImGui::GetCursorScreenPos();
    if (!ui_form_begin("joystick", labels, JOY_L_COUNT)) return;

    /* Polozky: None, Emulated on numeric keypad, + dostupna zarizeni */
    int combo_idx = 0;
    if (joyui->type == JOY_TYPE_NUM_KEYPAD)
        combo_idx = 1;
    else if (joyui->type == JOY_TYPE_JOYSTICK)
        combo_idx = 2 + joyui->selected_device_idx;

    char combo_items[IFACE_JOY_MAX_SYSDEVICES + 2][160];
    const char *combo_ptrs[IFACE_JOY_MAX_SYSDEVICES + 2];
    const int combo_count = joy_type_items(combo_items, combo_ptrs);

    /* Osetrit neplatny index */
    if (combo_idx < 0 || combo_idx >= combo_count)
        combo_idx = 0;

    ui_form_row(labels[JOY_L_CONTROLLED]);
    if (ui_combo("##joy_type", &combo_idx, combo_ptrs, combo_count))
    {
        if (combo_idx == 0)
        {
            joyui->type = JOY_TYPE_NONE;
            joyui->selected_device_idx = -1;
        }
        else if (combo_idx == 1)
        {
            joyui->type = JOY_TYPE_NUM_KEYPAD;
            joyui->selected_device_idx = -1;
        }
        else
        {
            joyui->type = JOY_TYPE_JOYSTICK;
            joyui->selected_device_idx = combo_idx - 2;
            joyui->sysdevice = g_iface_joy.available[joyui->selected_device_idx];

            /* Nastavit vychozi parametry */
            iface_joy_set_default_params(&joyui->params);
        }
    }

    /* Obsah podle vybraneho typu */
    if (joyui->type == JOY_TYPE_NUM_KEYPAD)
    {
        DrawNumpadMapping(labels);
    }
    else if (joyui->type == JOY_TYPE_JOYSTICK && joyui->selected_device_idx >= 0)
    {
        if (joyui->sysdevice.is_gamepad)
        {
            DrawGamepadConfig(joyui, labels);
        }
        else
        {
            DrawRawJoystickConfig(joyui, labels);
        }
    }

    /* Live status — zobrazit i pro numpad (ukazuje aktualni stav) */
    DrawLiveStatus(devid, joyui->type, labels);

    /* vyhradit výšku nejvyšší podoby obsahu, aby se okno s volbou ovládání neměnilo */
    ImGui::SetCursorScreenPos(body_pos);
    ImGui::Dummy(ImVec2(ui_px(UI_GRID), joy_tab_min_height()));

    ui_form_end();
}

/**
 * @brief Horní řádek okna: zaškrtávátko inicializace subsystému s nápovědou a tlačítko Rescan devices vpravo.
 *
 * Zaškrtnutí hned inicializuje joystickový subsystém SDL a prohledá
 * zařízení; tlačítko prohledá zařízení znovu (subsystém podle potřeby
 * inicializuje). Do nastavení se volba zapíše až tlačítkem OK nebo Apply.
 *
 * @param hint      Přeložená nápověda za zaškrtávátkem.
 * @param rescan    Popisek tlačítka (tvar z _L()).
 * @pre Uvnitř okna, mimo formulář.
 */
static void joy_draw_top_row(const char *hint, const char *rescan)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    ui_layout_push();
    const float h = ui_px(UI_CONTROL_H);
    const ImVec2 row = window->DC.CursorPos;
    const float right = row.x + floorf(ImGui::GetContentRegionAvail().x);

    if (ui_checkbox(_L("Initialize joystick subsystem"), &s_state.startup_joy_subsystem))
    {
        if (s_state.startup_joy_subsystem)
        {
            /* Inicializovat SDL joystick subsystem a naskenovat zarizeni */
            iface_joy_subsystem_init();
            iface_joy_rescan_devices();
        }
    }

    /* nápověda menším písmem, svisle na střed řádku */
    ImGui::SameLine(0.0f, ui_px(UI_GROUP_GAP));
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    const ImVec2 ts = ImGui::CalcTextSize(hint, NULL, false);
    const ImVec2 hp = window->DC.CursorPos;
    window->DrawList->AddText(ImVec2(floorf(hp.x), floorf(row.y + (h - ts.y) * 0.5f)), ui_col(UI_COL_TEXT_SECONDARY), hint);
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(ceilf(ts.x), h));

    /* tlačítko k pravému okraji obsahu */
    const float btn_w = ceilf(ImGui::CalcTextSize(rescan, NULL, true).x) + 2.0f * ui_px(UI_BUTTON_PAD_X);
    ImGui::SameLine(0.0f, ui_px(UI_GROUP_GAP));
    if (right - btn_w > window->DC.CursorPos.x) window->DC.CursorPos.x = right - btn_w;
    if (ui_button(rescan, UI_BUTTON_DEFAULT))
    {
        if (!SDL_WasInit(SDL_INIT_JOYSTICK))
        {
            iface_joy_subsystem_init();
        }
        iface_joy_rescan_devices();
    }
    ui_layout_pop();
}

/**
 * @brief Vykreslí okno Joystick Setup.
 *
 * Při otevření načte pracovní kopii z emulátoru (init_state_from_current()).
 * OK (i Enter) zavolá apply_changes() a okno zavře; Apply zavolá
 * apply_changes() a okno nechá otevřené (pracovní kopie pak odpovídá
 * použitému nastavení); Cancel, Esc a křížek okno zavřou bez zápisu
 * (změny použité tlačítkem Apply se nevracejí).
 *
 * @param p_open Příznak zobrazení okna; false = nic se nekreslí a pracovní kopie se zahodí.
 * @pre UI vlákno, uvnitř snímku ImGui; p_open není NULL. Volat každý snímek, i když je okno
 *      zavřené: jen tak se pracovní kopie zahodí i po zavření křížkem nebo z menu.
 */
void imgui_joy_setup_window(bool *p_open)
{
    if (!*p_open)
    {
        s_state.initialized = false;
        return;
    }

    /* Inicializace stavu pri prvnim otevreni */
    if (!s_state.initialized)
    {
        init_state_from_current();
    }

    /* přeložené texty; popisky všech podob obsahu určují jeden sloupec popisků */
    const char *labels[JOY_L_COUNT];
    labels[JOY_L_CONTROLLED] = _("Controlled by");
    labels[JOY_L_DEVICE] = _("Device");
    labels[JOY_L_TYPE] = _("Type");
    labels[JOY_L_DIRECTIONS] = _("Directions");
    labels[JOY_L_DEADZONE] = _("Deadzone");
    labels[JOY_L_TRIG1] = _("Trigger 1");
    labels[JOY_L_TRIG2] = _("Trigger 2");
    labels[JOY_L_XAXIS] = _("X Axis");
    labels[JOY_L_YAXIS] = _("Y Axis");
    const char *hint = _("Needed only for real gaming devices");
    const char *rescan = _L("Rescan devices");

    /* šířka okna: roleta zařízení ve formuláři a horní řádek se musí vejít bez zkrácení */
    char combo_items[IFACE_JOY_MAX_SYSDEVICES + 2][160];
    const char *combo_ptrs[IFACE_JOY_MAX_SYSDEVICES + 2];
    const int combo_count = joy_type_items(combo_items, combo_ptrs);
    float win_w = ui_form_fit_window_width(JOY_SETUP_WIN_W, labels, JOY_L_COUNT, ui_combo_fit_width(combo_ptrs, combo_count));
    {
        float top = ui_px(UI_CHECKBOX_SIZE) + ui_px(UI_ROW_GAP) + ceilf(ImGui::CalcTextSize(_L("Initialize joystick subsystem"), NULL, true).x);
        ImGui::PushFont(NULL, UI_FONT_SMALL);
        top += ui_px(UI_GROUP_GAP) + ceilf(ImGui::CalcTextSize(hint, NULL, false).x);
        ImGui::PopFont();
        top += ui_px(UI_GROUP_GAP) + ceilf(ImGui::CalcTextSize(rescan, NULL, true).x) + 2.0f * ui_px(UI_BUTTON_PAD_X);
        top += 2.0f * ui_px(UI_WINDOW_PAD);
        const float scale = ui_scale_get();
        const float top_logical = (scale > 0.0f) ? ceilf(top / scale) : 0.0f;
        if (top_logical > win_w) win_w = top_logical;
    }

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize;

    const st_UI_WINDOW_SPEC win_spec = { _("Joystick Setup"), "Joystick Setup##Joystick Setup", win_w, JOY_SETUP_WIN_H, win_w, 0.0f, flags,
                                         UI_WINDOW_PLACE_PORTRAIT, UI_WINDOW_KIND_FORM };
    if (ui_window_begin(&win_spec, p_open))
    {
        bool do_ok = false, do_apply = false;
        bool do_cancel = ui_window_escape_pressed();

        joy_draw_top_row(hint, rescan);
        ui_gap(UI_ROW_GAP);

        /* Záložky: Joystick 1 | Joystick 2 */
        if (ui_tabs_begin("joy_tabs"))
        {
            for (int i = 0; i < JOY_DEVID_COUNT; i++)
            {
                char tab_label[96];
                g_snprintf(tab_label, sizeof(tab_label), "%s %d###joy_tab_%d", _("Joystick"), i + 1, i);

                if (ui_tab(tab_label))
                {
                    char body_id[16];
                    g_snprintf(body_id, sizeof(body_id), "joy%d", i);
                    ui_tabs_body_begin(body_id);
                    DrawJoystickTab((en_JOY_DEVID)i, labels);
                    ui_tabs_body_end();
                }
            }
            ui_tabs_end();
        }

        /* Tlačítka Cancel / Apply / OK. Apply použije nastavení a okno nechá
         * otevřené (stav dialogu zůstává, odpovídá použitému nastavení);
         * Cancel pak už použité změny nevrací. */
        const char *buttons[] = { _L("Cancel"), _L("Apply"), _L("OK") };
        ui_dialog_footer_begin(NULL, buttons, 3);
        if (ui_dialog_footer_button(buttons[0], UI_BUTTON_DEFAULT)) do_cancel = true;
        if (ui_dialog_footer_button(buttons[1], UI_BUTTON_DEFAULT)) do_apply = true;
        if (ui_dialog_footer_button(buttons[2], UI_BUTTON_PRIMARY)) do_ok = true;
        ui_dialog_footer_end();

        if (do_ok)
        {
            apply_changes();
            *p_open = false;
            s_state.initialized = false;
        }
        else if (do_apply)
        {
            apply_changes();
        }
        else if (do_cancel)
        {
            *p_open = false;
            s_state.initialized = false;
        }
    }
    ui_window_end();
}

#else /* !HAVE_JOY */

/** @brief Joystick není na této platformě podporován: okno neexistuje, funkce nic nedělá. */
void imgui_joy_setup_window(bool *p_open)
{
    (void)p_open;
}

#endif /* HAVE_JOY */
