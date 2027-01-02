/**
 * @file   scanlines_overlay.cpp
 * @brief  Emulace scanlines CRT přes obraz hlavního okna (viz scanlines_overlay.h).
 *
 * @par Licence: GPLv3
 */

#include <stdint.h>
#include <glib.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>

#include "libs/imgui/imgui.h"
#include "imgui_impl_opengl3.h"

#include "scanlines_overlay.h"
#include "emulator/display.h"
#include "emulator/hw-generic/gdg/video.h"

/**
 * @brief Počet texelů vzoru na jeden rastrový řádek.
 *
 * Horní polovina (SCANLINES_PATTERN_ROWS / 2) je průhledná (obraz), dolní
 * černá (mezera). S lineárním filtrováním je přechod mezi nimi široký jeden
 * texel = 1/8 řádku. Se 2 texely by z filtrování vznikla trojúhelníková vlna:
 * obraz by nikde neměl plný jas a mezera plnou tmavost (změřeno při
 * zvětšení 3 a 4 px na řádek).
 */
#define SCANLINES_PATTERN_ROWS 8

/**
 * @brief Stav textury vzoru scanlines.
 *
 * @invariant tex != 0 jen tehdy, když se textura podařilo vytvořit;
 *            failed == true znamená, že se o vytvoření už nepokoušíme.
 */
typedef struct st_SCANLINES_TEX
{
    GLuint tex;  /**< OpenGL textura 1 x SCANLINES_PATTERN_ROWS texelů (viz SCANLINES_PATTERN_ROWS). */
    bool failed; /**< Vytvoření textury selhalo (efekt se nekreslí). */
} st_SCANLINES_TEX;

static st_SCANLINES_TEX s_scanlines = {0, false};

/**
 * @brief Vytvoří texturu vzoru, pokud ještě neexistuje.
 *
 * Wrap GL_REPEAT ve svislém směru umožní jednou texturou pokrýt všechny
 * řádky (souřadnice v jde 0 až počet zobrazených řádků), GL_LINEAR dá při
 * neceločíselném zvětšení plynulý přechod místo nerovnoměrně širokých čar.
 *
 * @return Identifikátor textury, nebo 0 při chybě (pak nastaví s_scanlines.failed).
 * @pre Aktivní OpenGL kontext hlavního okna.
 */
static GLuint scanlines_get_texture(void)
{
    if (s_scanlines.tex || s_scanlines.failed)
        return s_scanlines.tex;

    /* RGBA: horní polovina řádku = obraz beze změny, dolní = mezera mezi řádky. */
    uint8_t pattern[SCANLINES_PATTERN_ROWS * 4];
    for (int row = 0; row < SCANLINES_PATTERN_ROWS; row++)
    {
        pattern[row * 4 + 0] = 0;
        pattern[row * 4 + 1] = 0;
        pattern[row * 4 + 2] = 0;
        pattern[row * 4 + 3] = (row < SCANLINES_PATTERN_ROWS / 2) ? 0 : 255;
    };

    GLuint tex = 0;
    glGenTextures(1, &tex);
    if (!tex)
    {
        s_scanlines.failed = true;
        g_printerr("Scanlines: glGenTextures() failed, effect disabled\n");
        return 0;
    };

    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, SCANLINES_PATTERN_ROWS, 0, GL_RGBA, GL_UNSIGNED_BYTE, pattern);
    glBindTexture(GL_TEXTURE_2D, 0);

    s_scanlines.tex = tex;
    return tex;
}

/**
 * @brief Stav vzorkování pro kreslení vzoru: sampler, který měl renderer připojený před vzorem.
 *
 * Backend OpenGL3 od ImGui 1.92.8 kreslí textury přes vlastní sampler
 * (glBindSampler(), okraje GL_CLAMP_TO_EDGE), který má přednost před
 * nastavením textury. S ním by svislé GL_REPEAT vzoru neplatilo: za první
 * periodou by se všude bral poslední (černý) texel a obraz by jen rovnoměrně
 * ztmavl. Vzor se proto kreslí bez sampleru (platí nastavení textury, jako
 * v ImGui do 1.92.7) a pak se vrátí sampler, který byl připojený předtím.
 *
 * @invariant active == true jen mezi scanlines_sampler_off_cb() a
 *            scanlines_sampler_restore_cb() v téže obsluze RenderDrawData.
 */
typedef struct st_SCANLINES_SAMPLER
{
    PFNGLBINDSAMPLERPROC bind_sampler; /**< glBindSampler() z ovladače; NULL = ovladač ji nemá (OpenGL pod 3.3). */
    bool resolved;                     /**< Ukazatel bind_sampler už je zjištěný. */
    bool active;                       /**< Sampler je odpojený a čeká na vrácení. */
    unsigned int saved;                /**< Sampler připojený před vzorem (vrátí se po něm). */
} st_SCANLINES_SAMPLER;

static st_SCANLINES_SAMPLER s_sampler = {NULL, false, false, 0};

/**
 * @brief Callback draw listu: odpojí sampler rendereru, vzor se vzorkuje podle nastavení textury.
 *
 * Běží při vykreslování (ImGui_ImplOpenGL3_RenderDrawData()), ne při sestavování
 * UI: přímé volání glBindSampler() při sestavování by backend na začátku
 * kreslení přepsal. Nedělá nic, když renderer sampler nepoužívá (OpenGL pod
 * 3.3 nebo jiný renderer než OpenGL3); tam platí nastavení textury i bez toho.
 *
 * @param dl  Seznam kreslení (nepoužito).
 * @param cmd Příkaz callbacku (nepoužito).
 * @pre Aktivní OpenGL kontext hlavního okna, běží RenderDrawData backendu OpenGL3.
 * @post Když renderer sampler používá: na jednotce 0 není připojený žádný sampler,
 *       s_sampler.active == true a s_sampler.saved drží předchozí sampler.
 */
static void scanlines_sampler_off_cb(const ImDrawList *dl, const ImDrawCmd *cmd)
{
    (void)dl;
    (void)cmd;
    ImGui_ImplOpenGL3_RenderState *rs = ImGui_ImplOpenGL3_GetRenderState();
    if (!rs || !rs->UseBindSampler)
        return;

    if (!s_sampler.resolved)
    {
        s_sampler.bind_sampler = (PFNGLBINDSAMPLERPROC)SDL_GL_GetProcAddress("glBindSampler");
        s_sampler.resolved = true;
    };
    if (!s_sampler.bind_sampler)
        return;

    s_sampler.saved = rs->CurrentSampler;
    s_sampler.active = true;
    s_sampler.bind_sampler(0, 0);
    rs->CurrentSampler = 0;
}

/**
 * @brief Callback draw listu: vrátí sampler odpojený v scanlines_sampler_off_cb().
 *
 * @param dl  Seznam kreslení (nepoužito).
 * @param cmd Příkaz callbacku (nepoužito).
 * @pre Aktivní OpenGL kontext hlavního okna, běží RenderDrawData backendu OpenGL3.
 * @post Renderer kreslí dál se stejným samplerem jako před vzorem; s_sampler.active == false.
 */
static void scanlines_sampler_restore_cb(const ImDrawList *dl, const ImDrawCmd *cmd)
{
    (void)dl;
    (void)cmd;
    if (!s_sampler.active)
        return;
    s_sampler.active = false;

    ImGui_ImplOpenGL3_RenderState *rs = ImGui_ImplOpenGL3_GetRenderState();
    s_sampler.bind_sampler(0, s_sampler.saved);
    if (rs)
        rs->CurrentSampler = s_sampler.saved;
}

void imgui_scanlines_overlay(void)
{
    if (!DISPLAY_TEST_SCANLINES)
        return;

    GLuint tex = scanlines_get_texture();
    if (!tex)
        return;

    ImVec2 p_min = ImGui::GetItemRectMin();
    ImVec2 p_max = ImGui::GetItemRectMax();

    /* Jedna perioda vzoru na jeden zobrazený řádek framebufferu (= jeden rastrový řádek). */
    int row_count = VIDEO_DISPLAY_HEIGHT;
    display_get_visible_rows(NULL, &row_count, NULL);
    const float v_max = (float)row_count;
    const int alpha = (g_display.scanlines_intensity * 255 + 50) / 100;

    /* Vzor potřebuje svislé GL_REPEAT textury, sampler rendereru by ho přebil
     * (viz st_SCANLINES_SAMPLER). */
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddCallback(scanlines_sampler_off_cb, NULL);
    dl->AddImage((ImTextureID)(intptr_t)tex, p_min, p_max,
                 ImVec2(0.0f, 0.0f), ImVec2(1.0f, v_max),
                 IM_COL32(255, 255, 255, alpha));
    dl->AddCallback(scanlines_sampler_restore_cb, NULL);
}
