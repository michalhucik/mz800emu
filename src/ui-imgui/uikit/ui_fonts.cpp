/**
 * @file   ui_fonts.cpp
 * @brief  Písma UI: naplnění atlasu ImGui písmy Inter, JetBrains Mono a Lucide pro všechna okna i overlay menu.
 *
 * Kontrakty jsou v ui_fonts.h.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#include <glib.h>

#include "libs/imgui/imgui.h"

#include "ui-imgui/filechooser/res/CustomFont.cpp" /* data písma ikon výběru souborů (static) */
#include "ui-imgui/filechooser/res/CustomFont.h"
#include "ui-imgui/overlay/overlay_style.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_tokens.h"

/** @brief Neproporcionální písmo; NULL = nenačteno. */
static ImFont *s_mono = NULL;
/** @brief Tučnější písmo; NULL = nenačteno. */
static ImFont *s_bold = NULL;
/** @brief Písmo ikon Lucide; NULL = nenačteno. */
static ImFont *s_icons = NULL;

/**
 * @brief Rozsahy zálohy DroidSans: latinka včetně Latin Extended-A a B a cyrilice.
 *
 * Stejné rozsahy mělo základní písmo, dokud jím byl DroidSans. Rozsahy
 * v tomto souboru (GlyphRanges) glyfy zdroje neomezují; uplatní se jen
 * u rendereru bez dynamických textur, který glyfy připravuje předem.
 */
static const ImWchar s_fallback_ranges[] = {0x0020, 0x024F, 0x0400, 0x04FF, 0};

/** @brief Rozsah ikon výběru souborů (IGFD). */
static const ImWchar s_igfd_ranges[] = {ICON_MIN_IGFD, ICON_MAX_IGFD, 0};

/**
 * @brief Rozsahy glyfů mzglyphs.ttf.
 *
 * U+E000 je ikona kazety, U+E100 až U+E4FF čtyři znakové sady CG-ROM po
 * 256 znacích (E1xx = EU1, E2xx = EU2, E3xx = JP1, E4xx = JP2).
 */
static const ImWchar s_mzglyphs_ranges[] = {0xE000, 0xE000, 0xE100, 0xE4FF, 0};

/**
 * @brief Je cesta běžný soubor?
 *
 * ImFontAtlas::AddFontFromFileTTF() při chybějícím souboru hlásí chybu
 * uživatele ImGui, která v sestavení se zapnutými asserty ukončí proces;
 * existence se proto ověřuje předem.
 *
 * @param path Cesta nebo NULL.
 * @return true = soubor existuje.
 */
static bool ui_fonts_file_exists(const char *path)
{
    return path && g_file_test(path, G_FILE_TEST_IS_REGULAR);
}

/**
 * @brief Sloučí do písma glyfy mzglyphs.ttf, pokud soubor existuje.
 * @param atlas Atlas písem.
 * @param dst   Cílové písmo.
 * @param path  Cesta souboru mzglyphs.ttf nebo NULL.
 */
static void ui_fonts_merge_mzglyphs(ImFontAtlas *atlas, ImFont *dst, const char *path)
{
    if (!dst || !ui_fonts_file_exists(path)) return;
    ImFontConfig cfg;
    cfg.MergeMode = true;
    cfg.DstFont = dst;
    cfg.PixelSnapH = true;
    /* velikost sloučeného zdroje se bere poměrem k referenční velikosti prvního zdroje písma */
    atlas->AddFontFromFileTTF(path, UI_FONT_BASE * UI_FONTS_MZGLYPHS_RATIO, &cfg, s_mzglyphs_ranges);
}

bool ui_fonts_load(ImFontAtlas *atlas, const char *res_dir)
{
    s_mono = NULL;
    s_bold = NULL;
    s_icons = NULL;
    if (!atlas) {
        overlay_style_load_fonts(NULL, NULL);
        return false;
    }

    gchar *font_dir = res_dir ? g_build_filename(res_dir, "fonts", NULL) : NULL;
    gchar *base_path = font_dir ? g_build_filename(font_dir, UI_FONTS_BASE_FILE, NULL) : NULL;
    gchar *cjk_path = font_dir ? g_build_filename(font_dir, "NotoSansJP-Regular.ttf", NULL) : NULL;
    gchar *droid_path = font_dir ? g_build_filename(font_dir, "DroidSans.ttf", NULL) : NULL;
    gchar *mzglyphs_path = res_dir ? g_build_filename(res_dir, "symbols", "mzglyphs.ttf", NULL) : NULL;

    /* Bez Inter by prvním písmem atlasu bylo některé z dalších písem; základ pak dělá vestavěné písmo. Bitmapová
     * varianta jako dosud (AddFontDefault() by volila podle měřítka písma nastaveného v okamžiku volání). */
    const bool have_base = ui_fonts_file_exists(base_path);
    if (!have_base) {
        ImFontConfig builtin_cfg;
        builtin_cfg.SizePixels = UI_FONT_BASE;
        atlas->AddFontDefaultBitmap(&builtin_cfg);
    }

    /* Inter Regular (s japonskými znaky), Inter SemiBold, JetBrains Mono a ikony Lucide; Inter je v prázdném atlasu první */
    overlay_style_load_fonts(atlas, font_dir);
    ImFont *ui = NULL;
    overlay_style_fonts_loaded(&ui, &s_bold, &s_mono, &s_icons);
    ImFont *base = atlas->Fonts[0];
    IM_ASSERT(!have_base || base == ui);

    /* vestavěné písmo japonské znaky od overlay_style_load_fonts() nedostalo */
    if (!have_base && ui_fonts_file_exists(cjk_path)) {
        ImFontConfig cjk_cfg;
        cjk_cfg.MergeMode = true;
        cjk_cfg.DstFont = base;
        cjk_cfg.OversampleH = 2;
        cjk_cfg.OversampleV = 1;
        cjk_cfg.PixelSnapH = true;
        if (!overlay_style_add_shared_font(atlas, cjk_path, UI_FONT_BASE, &cjk_cfg, atlas->GetGlyphRangesJapanese())) {
            atlas->AddFontFromFileTTF(cjk_path, UI_FONT_BASE, &cjk_cfg, atlas->GetGlyphRangesJapanese());
        }
    }

    { /* ikony výběru souborů */
        ImFontConfig cfg;
        cfg.MergeMode = true;
        cfg.DstFont = base;
        cfg.PixelSnapH = true;
        atlas->AddFontFromMemoryCompressedBase85TTF(FONT_ICON_BUFFER_NAME_IGFD, UI_FONT_BASE, &cfg, s_igfd_ranges);
    }

    /* znaky Sharp do základního i neproporcionálního písma (pohled paměti je umí kreslit oběma) */
    ui_fonts_merge_mzglyphs(atlas, base, mzglyphs_path);
    ui_fonts_merge_mzglyphs(atlas, s_mono, mzglyphs_path);

    /* záloha za znaky, které základní písmo nemá: poslední zdroj, uplatní se jen tam, kde dřívější zdroje glyf nemají */
    if (ui_fonts_file_exists(droid_path)) {
        ImFontConfig cfg;
        cfg.MergeMode = true;
        cfg.DstFont = base;
        cfg.OversampleH = 3;
        cfg.OversampleV = 3;
        cfg.PixelSnapH = true;
        atlas->AddFontFromFileTTF(droid_path, UI_FONT_BASE, &cfg, s_fallback_ranges);
    }

    g_free(mzglyphs_path);
    g_free(droid_path);
    g_free(cjk_path);
    g_free(base_path);
    g_free(font_dir);
    return have_base;
}

ImFont *ui_font_text(void)
{
    if (!ImGui::GetCurrentContext()) return NULL;
    ImGuiIO &io = ImGui::GetIO();
    if (io.FontDefault) return io.FontDefault;
    return (io.Fonts && io.Fonts->Fonts.Size > 0) ? io.Fonts->Fonts[0] : NULL;
}

ImFont *ui_font_mono(void)
{
    return s_mono;
}

ImFont *ui_font_bold(void)
{
    return s_bold;
}

ImFont *ui_font_icons(void)
{
    return s_icons;
}
