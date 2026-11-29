#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_window.h"
#include "main.h"
#include "libs/sdlapp/sdlapp.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/auto_layout.h"
#include "libs/imgui/imgui.h"
#include "ui-imgui/uikit/ui_widgets.h" /* ui_tooltip_show(): bubliny se zalamováním */
#include <stdio.h>
#include <glib.h>
#include <string>
#include <stdint.h>
#include <stdbool.h>
#include "emulator/replay.h"
#include <glib.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#include "libs/sdlapp/sdlapp.h"

// Lokalizace
#include "i18n.h"

#include "ui/vkbd/ui_vkbd.h"
#include "ui-imgui/bootstrap/images.h"
#include "iface/iface_keyboard.h"

/* g_sdlapp je deklarovaný v main.h který už je include'd výše */

extern "C"
{
    void imgui_vkbd(bool *p_open);
};

typedef struct imgui_vkbd_t
{
    const st_VKBD_KEYDEF *vkdef;
    size_t count;
    ui_glimage_t **img;
} imgui_vkbd_t;

static imgui_vkbd_t g_vkbd_main[] = {
    {vk_row1_def, 0, NULL},
    {vk_row2_def, 0, NULL},
    {vk_row3_def, 0, NULL},
    {vk_row4_def, 0, NULL},
    {vk_row5_def, 0, NULL},
    {NULL, 0, NULL}};

static imgui_vkbd_t g_vkbd_others[] = {
    {vk_row0a_def, 0, NULL},
    {vk_row0b_def, 0, NULL},
    {vk_cursorUp_def, 0, NULL},
    {vk_cursorLR_def, 0, NULL},
    {vk_cursorDown_def, 0, NULL},
    {NULL, 0, NULL}};

bool imgui_vkbd_init(imgui_vkbd_t *vkbd)
{
    if (vkbd == NULL)
        return false;

    size_t i = 0;
    while (vkbd[i].vkdef != NULL)
    {
        const st_VKBD_KEYDEF *vkdef = vkbd[i].vkdef;
        size_t j = 0;
        while (vkdef[j].scancode != 0)
        {
            char *rel = g_strconcat(VKBD_IMAGE_BASE_PATH, vkdef[j].filename, (char *)NULL);
            char *fullpath_c = sdlapp_paths_resolve_home(g_sdlapp->paths, rel);
            g_free(rel);
            ui_glimage_t *img = imgui_images_append(vkdef[j].filename, fullpath_c);
            g_free(fullpath_c);
            if (!img)
            {
                fprintf(stderr, "Failed to load image: %s\n", vkdef[j].filename);
                return false;
            };
            j++;

            if (vkbd[i].count < j)
            {
                if (vkbd[i].img == NULL)
                {
                    vkbd[i].img = (ui_glimage_t **)g_malloc(sizeof(ui_glimage_t *) * j);
                    if (vkbd[i].img == NULL)
                    {
                        fprintf(stderr, "Failed to allocate memory for vkbd[%zu].img\n", i);
                        return false;
                    };
                }
                else
                {
                    vkbd[i].img = (ui_glimage_t **)g_realloc(vkbd[i].img, sizeof(ui_glimage_t *) * j);
                    if (vkbd[i].img == NULL)
                    {
                        fprintf(stderr, "Failed to reallocate memory for vkbd[%zu].img\n", i);
                        return false;
                    };
                };

                vkbd[i].count = j;
            };

            vkbd[i].img[j - 1] = img;
        };
        i++;
    };

    return true;
};

/**
 * @brief Sloupec matice klávesnice klávesy, kterou drží myš (-1 = žádná).
 *
 * Myší jde držet jen jedna klávesa naráz. Zapisuje imgui_vkbd_draw_row()
 * při stisku, nuluje imgui_vkbd_release_held().
 */
static int s_held_column = -1;
/** @brief Bit sloupce s_held_column držené klávesy (platí jen při s_held_column >= 0). */
static int s_held_bit = 0;

/**
 * @brief Uvolní klávesu, kterou drží myš (je-li nějaká).
 *
 * Volá se při puštění tlačítka myši kdekoli (i mimo klávesu a mimo okno),
 * před stiskem jiné klávesy a při zavření okna: klávesa jinak zůstala
 * stisknutá v matici okna (g_pio8255.vkbd_matrix), dokud ji uživatel znovu
 * neklikl.
 *
 * @post s_held_column == -1; uvolnění je zařazené pro emu vlákno
 *       (replay_host_vkbd_set()).
 * @pre UI vlákno.
 */
static void imgui_vkbd_release_held(void)
{
    if (s_held_column < 0)
        return;
    replay_host_vkbd_set(s_held_column, s_held_bit, false);
    s_held_column = -1;
}

/**
 * @brief Vykreslí řadu obrázků a přidá hover/klik detekci pomocí pozice myši.
 *
 * Klávesy samy nejsou položkami ImGui; myš nad nimi patří ploše kláves
 * (neviditelné tlačítko z imgui_vkbd()), proto se klávesa bere za najetou
 * jen při @p area_hovered.
 *
 * @param vkbd         Struktura s polem obrázků a jejich počtem.
 * @param x            Počáteční X souřadnice relativně k oknu.
 * @param y            Počáteční Y souřadnice relativně k oknu.
 * @param scale        Měřítko pro škálování obrázků.
 * @param area_hovered Plocha kláves je pod myší (ImGui::IsItemHovered() plochy: ne přes jiné okno nad klávesnicí).
 */
void imgui_vkbd_draw_row(imgui_vkbd_t *vkbd, int x, int y, float scale, bool area_hovered)
{
    ImDrawList *draw_list = ImGui::GetWindowDrawList();
    ImVec2 base_pos = ImGui::GetCursorScreenPos(); // pozice okna na obrazovce
    ImVec2 pos = ImVec2(base_pos.x + x, base_pos.y + y);
    ImVec2 mouse = ImGui::GetIO().MousePos;

    for (size_t i = 0; i < vkbd->count; i++)
    {
        ui_glimage_t *img = vkbd->img[i];
        if (img != NULL)
        {
            bool is_active = ui_vkbd_is_active(&vkbd->vkdef[i]);

            ImVec2 size = ImVec2(img->width * scale, img->height * scale);
            ImVec2 p1 = pos;
            ImVec2 p2 = ImVec2(pos.x + size.x, pos.y + size.y);

            // Detekce hoveru
            bool hovered = area_hovered &&
                           mouse.x >= p1.x && mouse.x <= p2.x &&
                           mouse.y >= p1.y && mouse.y <= p2.y;

            // Posun při aktivaci (napodobení stisknutí)
            if (is_active)
            {
                p1.y += 4 * scale;
                p2.y += 4 * scale;
            };

            // Tint pro aktivní tlačítko (např. stmavení)
            ImU32 tint = is_active ? IM_COL32(200, 200, 200, 255) : IM_COL32(255, 255, 255, 255);

            // Vykreslení obrázku
            draw_list->AddImage(img->texture, p1, p2, ImVec2(0, 0), ImVec2(1, 1), tint);

            // Hover efekt
            if (hovered)
            {
                draw_list->AddRect(p1, p2, IM_COL32(255, 255, 0, 255), 0.0f, 0, ui_px(1.0f));

                // Hint s PC ekvivalentem pro "neintuitivně" mapované klávesy
                // (GRAPH, ALPHA, BLANK, @, ?, LIBRA, ...). Ostatní klávesy
                // vrátí NULL = bez tooltipu.
                const char *pc_hint = ui_vkbd_pc_hint(vkbd->vkdef[i].scancode);
                if (pc_hint != NULL)
                {
                    ui_tooltip_show(_(pc_hint));
                };
            };

            // if (is_active)
            // {
            //     // g_print("Key %s is active\n", vkbd->vkdef[i].filename);
            //     // Pokud je klávesa aktivní, nastavíme barvu na zelenou
            //     draw_list->AddRectFilled(pos, ImVec2(pos.x + img->width * scale, pos.y + img->height * scale), IM_COL32(0, 255, 0, 255));
            // };

            // Detekce kliknutí: stisk nad klávesou; uvolnění řeší
            // imgui_vkbd_release_held() při puštění tlačítka kdekoli
            if (hovered && ImGui::IsMouseClicked(0))
            {
                imgui_vkbd_release_held();
                replay_host_vkbd_set(vkbd->vkdef[i].mzcolumn, vkbd->vkdef[i].mzbit, true);
                s_held_column = vkbd->vkdef[i].mzcolumn;
                s_held_bit = vkbd->vkdef[i].mzbit;
            };

            // Posun pro další obrázek
            pos.x += size.x;
        };
    };
};

/*
 * imgui_vkbd() se volá každý snímek, i při zavřeném okně (main_window.cpp):
 * zavřené okno uvolní klávesu, kterou myš držela v okamžiku zavření.
 */
void imgui_vkbd(bool *p_open)
{
    if (!*p_open)
    {
        imgui_vkbd_release_held();
        return;
    };

    if (g_vkbd_main[0].img == NULL)
    {
        if (!imgui_vkbd_init(g_vkbd_main))
            return;

        if (!imgui_vkbd_init(g_vkbd_others))
            return;
    };

    int key_width = g_vkbd_main[0].img[0]->width;
    int key_height = g_vkbd_main[0].img[0]->height;
    float scale = 1.5f;

    ImGuiWindowFlags flags =
        //ImGuiWindowFlags_AlwaysAutoResize | // Okno se automaticky přizpůsobí obsahu
        ImGuiWindowFlags_NoResize |         // Zakáže změnu velikosti
        ImGuiWindowFlags_NoScrollbar | // Zakáže scrollbar
        ImGuiWindowFlags_NoCollapse |  // Zakáže možnost sbalení okna
        ImGuiWindowFlags_NoDocking;    // Zakáže možnost dockování

    //ImGui::SetNextWindowSize(ImVec2(1200, 768), ImGuiCond_FirstUseEver);
#if MZARCH == 700
    const char *vkbd_title = _("MZ-700 Virtual Keyboard");
    const char *vkbd_id = "MZ-700 Virtual Keyboard##MZ-700 Virtual Keyboard";
#elif MZARCH == 1500
    const char *vkbd_title = _("MZ-1500 Virtual Keyboard");
    const char *vkbd_id = "MZ-1500 Virtual Keyboard##MZ-1500 Virtual Keyboard";
#else
    const char *vkbd_title = _("MZ-800 Virtual Keyboard");
    const char *vkbd_id = "MZ-800 Virtual Keyboard##MZ-800 Virtual Keyboard";
#endif
    const st_UI_WINDOW_SPEC win_spec = { vkbd_title, vkbd_id, 400.0f, 171.0f, 0.0f, 0.0f, flags, UI_WINDOW_PLACE_PORTRAIT };
    ui_window_begin(&win_spec, p_open);

    int x = 0;
    int y = 0;

    int others0_x = (key_width * (15.5f + 1.5f) * scale);
    int others1_x = others0_x + (key_width * 0.75f * scale);
    int spacebar_x = (key_width * (1.5f + 1.5f) * scale);

    /* Plocha kláves (šest řad, šířka jako okno) je jedno neviditelné tlačítko: stisk na klávese pak
     * patří položce a ImGui nezačne posouvat okno (klik do "prázdné" plochy okna by ho posouval spolu
     * s myší a klávesu by tah nikdy neopustil). Okno jde posunout jen za titulek. Klávesy se dál
     * kreslí a trefují podle polohy myši; tlačítko nic nekreslí, vzhled okna se nemění. */
    const ImVec2 keys_origin = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##vkbd_keys", ImVec2((float)(others1_x + key_width * 3 * scale), 6.0f * key_height * scale));
    const bool keys_hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    ImGui::SetCursorScreenPos(keys_origin);

    imgui_vkbd_draw_row(&g_vkbd_others[0], x, y, scale, keys_hovered);
    imgui_vkbd_draw_row(&g_vkbd_others[1], others0_x, y, scale, keys_hovered);

    x = 0;
    y += key_height * scale;
    imgui_vkbd_draw_row(&g_vkbd_main[0], x, y, scale, keys_hovered);

    y += key_height * scale;
    imgui_vkbd_draw_row(&g_vkbd_main[1], x, y, scale, keys_hovered);
    imgui_vkbd_draw_row(&g_vkbd_others[2], others1_x, y, scale, keys_hovered);

    y += key_height * scale;
    imgui_vkbd_draw_row(&g_vkbd_main[2], x, y, scale, keys_hovered);
    imgui_vkbd_draw_row(&g_vkbd_others[3], others0_x, y, scale, keys_hovered);

    y += key_height * scale;
    imgui_vkbd_draw_row(&g_vkbd_main[3], x, y, scale, keys_hovered);
    imgui_vkbd_draw_row(&g_vkbd_others[4], others1_x, y, scale, keys_hovered);

    y += key_height * scale;
    imgui_vkbd_draw_row(&g_vkbd_main[4], spacebar_x, y, scale, keys_hovered);

    /* tlačítko myši už není dole (puštěné kdekoli): držená klávesa se uvolní */
    if (!ImGui::IsMouseDown(0))
        imgui_vkbd_release_held();

    ImGui::SetWindowSize(ImVec2(others1_x + (key_width * 3 * scale), y + key_height * 2.5f * scale), ImGuiCond_Always);

    g_gui->VkbdWindowHasFocus = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);

    // if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyPressed(ImGuiKey_Escape))
    // {
    //     *p_open = false;
    // };

    ui_window_end();
    return;
}