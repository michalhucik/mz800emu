/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file plotter_window.cpp
 * @brief GUI okno plotteru Sharp MZ-1P16 - implementace.
 *
 * Okno se živým náhledem kresby plotteru. Náhled kreslí buffer tahů
 * @ref g_mz1p16 přes ImGui DrawList (AddLine tloušťky ui_px(1), žádné
 * tečky - čisté linie jako skutečný plotter). Souřadnice v krocích motorů
 * se mapují na pixely zoomem (px na krok) uvnitř vnořeného okna s rolováním
 * (Y roste dolů, jako papír vyjíždějící z plotteru). Kreslí se jen tahy,
 * které zasahují do viditelné části vnořeného okna (V251, měřeno testem
 * ui-d12-debug s MZTEST_PL_PERF).
 *
 * Barvy karuselu (index 0-3): vizuální pořadí self-testu je černá, modrá,
 * zelená, červená, ale spatial index sekvence je 0,3,2,1 - proto je
 * case 1=červená, 2=zelená, 3=modrá. Barvy per a papíru napodobují
 * skutečný papír a inkoust, proto nejsou z tokenů vzhledu (rozhodnutí D12
 * bod 10); ostatní barvy okna (značka vozíku, rámeček vzorku) z tokenů jsou.
 *
 * Rozvržení: jedna nástrojová lišta - Save... (export PNG přes souborový
 * dialog, bez kresby zakázané) a Clear paper (s kresbou se zeptá; smaže
 * kresbu a resetuje plotter), skupina fyzických tlačítek plotteru Reset
 * (papír zachová), Paper feed (posunuje papír, dokud je držené, T1=0)
 * a Self-test (kreslicí self-test; kresbu smaže, s kresbou se proto zeptá), vpravo Zoom (px na krok) a přepínač Show
 * carriage. Pod lištou papír na kartě, dole stavový řádek: kontrolka
 * a Connected / Not connected (nebo na chvíli výsledek uložení), vpravo
 * X, Y, vzorek a jméno barvy pera, stav pera, Busy / Idle a počet tahů.
 *
 * Vztah okno <-> plotter (S12 Z2, vrácené původní chování): v GUI je okno
 * připojením plotteru. Otevření okna plotter připojí, zavření (křížek, Esc)
 * odpojí (mz1p16_request_set_active(), plotter_sync_connection()). Volba
 * --mz1p16 nebo INI [MZ1P16] active při startu okno rovnou otevřou, takže
 * připojení ze startu se neztratí. Položky nabídky HW & Devices > Printer
 * okno jen otevírají a zavírají. V režimu --headless se okno nekreslí
 * a připojení určuje jen start.
 *
 * Reset, tlačítko Paper feed a kreslicí self-test provede emu vlákno
 * (mz1p16_request.h): reset mění i stav tiskárny, který vlastní zámek
 * plotteru nechrání, a provedený zásah zvedne revizi stavu. Export PNG
 * čte buffer tahů pod zámkem plotteru.
 */

#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_window.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "main.h"
#include "libs/imgui/imgui.h"
#include <stdio.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <math.h>
#include <string>
#include <glib.h>
#include <glib/gstdio.h>

#include "i18n.h"

#include "mzarch/mzarch_config.h"

#include "ui-imgui/plotter/plotter_window.h"

#if (MZARCH == 800) || (MZARCH == 1500)
#include "libs/igfd/ImGuiFileDialog.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#include "emulator/cfgmain.h"
#include "libs/cfgfile/cfgroot.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgelement.h"
#include "emulator/hw-generic/mz1p16/mz1p16.h"
#include "emulator/hw-generic/mz1p16/mz1p16_emu.h"
#include "emulator/hw-generic/mz1p16/mz1p16_request.h"
#include "emulator/debugger/png_encode.h"
#endif

#if (MZARCH == 800) || (MZARCH == 1500)

/* --- Rozměry a meze (logické px, ui_px()) --- */

/** @brief Nejmenší výchozí šířka okna: papír při výchozím zoomu (554 x 1,5 + okraje) se vejde bez vodorovného posuvníku; delší přeložená lišta ji zvětší (plotter_default_width()). */
#define PLOTTER_WIN_W 1000.0f
/** @brief Výchozí výška okna. */
#define PLOTTER_WIN_H 620.0f
/** @brief Nejmenší šířka okna. */
#define PLOTTER_WIN_MIN_W 560.0f
/** @brief Nejmenší výška okna. */
#define PLOTTER_WIN_MIN_H 360.0f
/** @brief Nejmenší zoom náhledu (px na krok motoru). */
#define PLOTTER_ZOOM_MIN 0.1f
/** @brief Největší zoom náhledu (px na krok motoru). */
#define PLOTTER_ZOOM_MAX 3.0f
/** @brief Výchozí zoom náhledu (px na krok motoru); i hodnota po dvojkliku na posuvník. */
#define PLOTTER_ZOOM_DEFAULT 1.5f
/** @brief Šířka posuvníku zoomu včetně pole hodnoty. */
#define PLOTTER_ZOOM_W 220.0f
/** @brief Okraj papíru kolem kresby (vlevo, vpravo, nahoře, dole). */
#define PLOTTER_PAPER_MARGIN 5.0f
/** @brief Vnitřní okraj karty s papírem. */
#define PLOTTER_CANVAS_PAD 8.0f
/** @brief Nejmenší volná výška pod začátkem role, ve které se ukáže prázdný stav. */
#define PLOTTER_EMPTY_MIN_H 140.0f
/** @brief Strana vzorku barvy pera ve stavovém řádku. */
#define PLOTTER_SWATCH 10.0f
/** @brief Mezera mezi vzorkem barvy a jménem barvy. */
#define PLOTTER_SWATCH_GAP 4.0f
/** @brief Poloměr kolečka značky vozíku. */
#define PLOTTER_MARKER_R 3.0f
/** @brief Tloušťka čar značky vozíku. */
#define PLOTTER_MARKER_LINE 1.5f
/** @brief Rezerva papíru nad a pod kresbou (kroky motoru). */
#define PLOTTER_RESERVE_STEPS 8
/** @brief Jak dlouho stavový řádek ukazuje výsledek uložení (s). */
#define PLOTTER_STATUS_SECONDS 5.0

/** @brief Klíč souborového dialogu Save... (IGFD). */
static const char *const PLOTTER_SAVE_KEY = "PlotterSavePng";

/**
 * @brief Stav okna (jen UI vlákno).
 *
 * Invarianty: `zoom` se před kreslením ořízne do PLOTTER_ZOOM_MIN až
 * PLOTTER_ZOOM_MAX; `bbox.n` <= g_mz1p16.n_strokes v okamžiku poslední
 * aktualizace; `status` je prázdný, nebo platí do `status_until`.
 */
static struct
{
    float zoom;               /**< Zoom náhledu (logické px na krok motoru, na skutečné px násobí měřítko UI); INI [PLOTTER_UI] zoom. */
    int show_carriage;        /**< 1 = kreslit značku vozíku; INI [PLOTTER_UI] show_carriage (BOOL vyžaduje int). */
    bool paper_feed_held;     /**< Uživatel drží tlačítko Paper feed (T1=0 zařazeno). */
    bool confirm_clear;       /**< Dotaz Clear Paper? je otevřený (ui_confirm_modal()). */
    bool confirm_selftest;    /**< Dotaz Run Self-test? je otevřený (Self-test nad kresbou, ui_confirm_modal()). */
    bool cfg_registered;      /**< imgui_plotter_window_cfg_init() už proběhlo. */
    char status[512];         /**< Výsledek uložení pro stavový řádek (přeložený); "" = žádný. */
    en_UI_STATUS status_tone; /**< Barva hlášky `status`. */
    double status_until;      /**< ImGui::GetTime(), do kdy se `status` ukazuje. */
    bool error_open;          /**< Modál Save Failed je otevřený. */
    char error_text[1024];    /**< Text modálu Save Failed (příčina, soubor, systémová chyba). */
    /** @brief Mezipaměť svislého rozsahu tahů: tahy se jen přidávají na konec, smazání vrátí n_strokes na 0. */
    struct
    {
        uint32_t n;             /**< Počet tahů, které rozsah zahrnuje (0 = prázdný). */
        st_MZ1P16_Stroke first; /**< Kopie prvního tahu: jiný první tah = kresba se mezitím smazala a začala znovu. */
        int32_t miny, maxy;     /**< Nejmenší a největší Y tahů 0 až n - 1 (kroky). */
    } bbox;
    uint32_t drawn;           /**< Počet tahů nakreslených v posledním snímku (pro testy a měření). */
} s_pw = { PLOTTER_ZOOM_DEFAULT, 1, false, false, false, false, "", UI_STATUS_IDLE, 0.0, false, "", { 0, { 0, 0, 0, 0, 0 }, 0, 0 }, 0 };

/**
 * @brief Mapuje index barvy karuselu na RGB (ImU32).
 *
 * Vizuální pořadí self-testu je černá, modrá, zelená, červená, ale spatial
 * index sekvence je 0,3,2,1 - proto se index 1 kreslí červeně, 2 zeleně,
 * 3 modře. Barvy inkoustu nejsou z tokenů (rozhodnutí D12 bod 10).
 *
 * @param idx Index barvy 0-3 (vyšší bity ignorovány).
 * @return Barva pera jako ImU32 (RGBA, alpha 255).
 */
static ImU32 plotter_color_u32(uint8_t idx)
{
    switch (idx & 3)
    {
    case 0: return IM_COL32(20, 20, 20, 255);   /* černá (tmavě šedá pro viditelnost) */
    case 1: return IM_COL32(220, 50, 50, 255);  /* červená */
    case 2: return IM_COL32(30, 170, 60, 255);  /* zelená */
    case 3: return IM_COL32(40, 90, 220, 255);  /* modrá */
    default: return IM_COL32(0, 0, 0, 255);
    }
}

/**
 * @brief Vrátí přeložený název barvy pera.
 * @param idx Index barvy 0-3 (vyšší bity ignorovány).
 * @return Přeložený text (statický řetězec katalogu).
 */
static const char *plotter_color_name(uint8_t idx)
{
    switch (idx & 3)
    {
    case 0: return _("Black");
    case 1: return _("Red");
    case 2: return _("Green");
    default: return _("Blue");
    }
}

/**
 * @brief Nastaví výsledek pro stavový řádek na PLOTTER_STATUS_SECONDS.
 * @param tone Barva textu (UI_STATUS_OK = úspěch).
 * @param fmt  Formát printf (přeložený).
 * @post Stavový řádek ukazuje hlášku místo stavu připojení, dokud nevyprší.
 */
static void plotter_status_set(en_UI_STATUS tone, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s_pw.status, sizeof(s_pw.status), fmt, ap);
    va_end(ap);
    s_pw.status_tone = tone;
    s_pw.status_until = ImGui::GetTime() + PLOTTER_STATUS_SECONDS;
}

/**
 * @brief Svislý rozsah všech tahů (kroky) s mezipamětí přes snímky.
 *
 * Jádro tahy jen přidává na konec bufferu a smazání papíru vrací
 * n_strokes na 0 (mz1p16_clear_drawing()). Rozsah se proto počítá jen
 * z nových tahů od minulého volání; menší počet nebo jiný první tah než
 * minule znamená smazanou a znovu začatou kresbu a rozsah se spočítá celý.
 * Smazání a nová kresba delší než minulá v rámci jednoho snímku UI by
 * mezipaměť nepoznala, pokud by první tah vyšel stejný (hypotéza, že to
 * nenastane: plotter kreslí jednotky tahů za snímek).
 *
 * @param n    Počet platných tahů (g_mz1p16.n_strokes).
 * @param miny Výstup: nejmenší Y.
 * @param maxy Výstup: největší Y.
 * @return false = žádné tahy (výstupy beze změny).
 * @pre Volající drží mz1p16_emu_lock().
 */
static bool plotter_bbox_y(uint32_t n, int32_t *miny, int32_t *maxy)
{
    if (n == 0)
    {
        s_pw.bbox.n = 0;
        return false;
    }
    const st_MZ1P16_Stroke *st = g_mz1p16.strokes;
    if (s_pw.bbox.n > n || (s_pw.bbox.n > 0 && memcmp(&s_pw.bbox.first, &st[0], sizeof(st[0])) != 0))
        s_pw.bbox.n = 0;
    if (s_pw.bbox.n == 0)
    {
        s_pw.bbox.miny = s_pw.bbox.maxy = st[0].y0;
        s_pw.bbox.first = st[0];
    }
    for (uint32_t i = s_pw.bbox.n; i < n; i++)
    {
        const int32_t a = st[i].y0, b = st[i].y1;
        if (a < s_pw.bbox.miny) s_pw.bbox.miny = a;
        if (a > s_pw.bbox.maxy) s_pw.bbox.maxy = a;
        if (b < s_pw.bbox.miny) s_pw.bbox.miny = b;
        if (b > s_pw.bbox.maxy) s_pw.bbox.maxy = b;
    }
    s_pw.bbox.n = n;
    *miny = s_pw.bbox.miny;
    *maxy = s_pw.bbox.maxy;
    return true;
}

/**
 * @brief Vykreslí papír s kresbou a značkou vozíku do vnořeného okna přes DrawList.
 *
 * Každý zaznamenaný tah @ref st_MZ1P16_Stroke (úsečka x0,y0 -> x1,y1
 * v krocích motorů) je jedna čára (AddLine, tloušťka ui_px(1)) v barvě
 * tahu; spojitost tahů řeší jádro (mz1p16.c record_stroke: úsečka jen při
 * pohybu se spuštěným perem). Kreslí se jen tahy, jejichž obdélník zasahuje
 * do viditelné části vnořeného okna (ořez v krocích motoru, se zaokrouhlením
 * o krok na každou stranu); dřív se kreslily všechny (až 131 072 AddLine
 * za snímek, V251).
 *
 * Papír má PEVNOU šířku (MZ1P16_PAPER_WIDTH_STEPS, dojezd vozíku) a kresba
 * leží v absolutních souřadnicích od X = 0 (levý doraz = levý okraj papíru),
 * bez vystřeďování kresby; papír sám je vodorovně na středu karty, když je
 * karta širší. Výška role roste s kresbou i s polohou vozíku (Paper feed
 * posouvá papír i bez kresby), s rezervou PLOTTER_RESERVE_STEPS nahoře
 * i dole. S kresbou papír vyplní aspoň viditelnou výšku; prázdný papír
 * ukáže jen začátek role a pod ním prázdný stav s návodem (ui_empty_state()
 * kreslí barvami tokenů, které by na světlém papíře nebyly čitelné).
 *
 * @param active Plotter je připojený (značka vozíku).
 * @return Počet nakreslených tahů.
 * @pre Uvnitř vnořeného okna náhledu; volající drží mz1p16_emu_lock().
 */
static uint32_t plotter_render_preview(bool active)
{
    ImVec2 avail = ImGui::GetContentRegionAvail();
    if (avail.x < 16.0f) avail.x = 16.0f;
    if (avail.y < 16.0f) avail.y = 16.0f;

    /* zoom je v logických px na krok: papír má v každém měřítku UI stejnou velikost vůči oknu */
    const float zoom = s_pw.zoom * ui_scale_get();
    const float margin = ui_px(PLOTTER_PAPER_MARGIN);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const uint32_t n = g_mz1p16.n_strokes;

    int32_t miny = 0, maxy = 0;
    const bool has_strokes = plotter_bbox_y(n, &miny, &maxy);

    /* Výška role: tahy i aktuální poloha vozíku, horní okraj nejvýš Y = 0. */
    const int32_t cy = g_mz1p16.sy.pos;
    int32_t lo = has_strokes ? miny : 0;
    int32_t hi = has_strokes ? maxy : 0;
    if (cy < lo) lo = cy;
    if (cy > hi) hi = cy;
    if (lo > 0) lo = 0;
    if (hi < 0) hi = 0;
    const int32_t top_y = lo - PLOTTER_RESERVE_STEPS;
    const int32_t bot_y = hi + PLOTTER_RESERVE_STEPS;

    const float paper_w = floorf((float)MZ1P16_PAPER_WIDTH_STEPS * zoom + 2.0f * margin);
    const float draw_h = floorf((float)(bot_y - top_y) * zoom + 2.0f * margin);
    const float paper_h = (has_strokes && draw_h < avail.y) ? avail.y : draw_h;
    const float offset_x = (avail.x > paper_w) ? floorf((avail.x - paper_w) * 0.5f) : 0.0f;

    /* Počátek = kurzor (respektuje rolování vnořeného okna). */
    const ImVec2 cur = ImGui::GetCursorScreenPos();
    const ImVec2 p0(cur.x + offset_x, cur.y);
    const ImVec2 p1(p0.x + paper_w, p0.y + paper_h);

    /* Papír a jeho rámeček (barvy papíru mimo tokeny, rozhodnutí D12 bod 10). */
    dl->AddRectFilled(p0, p1, IM_COL32(255, 255, 255, 255));
    dl->AddRect(p0, p1, IM_COL32(160, 160, 160, 255));

    /* Kresba: X = 0 vlevo, top_y na horním okraji kreslicí plochy (záporné Y se vejdou). */
    const float ox = p0.x + margin;
    const float oy = p0.y + margin - (float)top_y * zoom;
    uint32_t drawn = 0;
    dl->PushClipRect(p0, p1, true);
    if (has_strokes)
    {
        /* viditelná část v krocích motoru (ořez vnořeného okna průnikem s papírem) */
        const ImVec2 cmin = dl->GetClipRectMin();
        const ImVec2 cmax = dl->GetClipRectMax();
        const int32_t vx0 = (int32_t)floorf((cmin.x - ox) / zoom) - 1;
        const int32_t vx1 = (int32_t)ceilf((cmax.x - ox) / zoom) + 1;
        const int32_t vy0 = (int32_t)floorf((cmin.y - oy) / zoom) - 1;
        const int32_t vy1 = (int32_t)ceilf((cmax.y - oy) / zoom) + 1;
        const float thick = ui_px(1.0f);
        for (uint32_t i = 0; i < n; i++)
        {
            const st_MZ1P16_Stroke *s = &g_mz1p16.strokes[i];
            const int32_t sy0 = (s->y0 < s->y1) ? s->y0 : s->y1;
            const int32_t sy1 = (s->y0 < s->y1) ? s->y1 : s->y0;
            if (sy1 < vy0 || sy0 > vy1) continue;
            const int32_t sx0 = (s->x0 < s->x1) ? s->x0 : s->x1;
            const int32_t sx1 = (s->x0 < s->x1) ? s->x1 : s->x0;
            if (sx1 < vx0 || sx0 > vx1) continue;
            const ImVec2 a(ox + (float)s->x0 * zoom, oy + (float)s->y0 * zoom);
            const ImVec2 b(ox + (float)s->x1 * zoom, oy + (float)s->y1 * zoom);
            dl->AddLine(a, b, plotter_color_u32(s->color), thick);
            drawn++;
        }
    }

    /* Živá značka polohy vozíku a pera (volitelná): křížek a kolečko; pero dole plné červené, nahoře duté modré. */
    if (s_pw.show_carriage && active)
    {
        const float mx = ox + (float)g_mz1p16.sx.pos * zoom;
        const float my = oy + (float)g_mz1p16.sy.pos * zoom;
        const bool down = g_mz1p16.pen_down;
        const ImU32 col = ui_col(down ? UI_COL_RED : UI_COL_ACCENT);
        const float r = ui_px(PLOTTER_MARKER_R);
        const float lw = ui_px(PLOTTER_MARKER_LINE);
        const float arm = r + ui_px(1.0f);
        dl->AddLine(ImVec2(mx - arm, my), ImVec2(mx + arm, my), col, lw);
        dl->AddLine(ImVec2(mx, my - arm), ImVec2(mx, my + arm), col, lw);
        if (down)
            dl->AddCircleFilled(ImVec2(mx, my), r, col, 12);
        else
            dl->AddCircle(ImVec2(mx, my), r, col, 12, lw);
    }
    dl->PopClipRect();

    /* Neviditelné tlačítko velikosti papíru: vnořené okno podle něj nabídne posuvníky. */
    ImGui::InvisibleButton("##plotter_paper", ImVec2(offset_x + paper_w, paper_h));

    /* Při držení Paper feed (papír vyjíždí) roluj dolů, ať je vidět spodní okraj role. */
    if (s_pw.paper_feed_held)
        ImGui::SetScrollY(ImGui::GetScrollMaxY());

    /* Prázdný papír: návod na tmavé ploše karty pod začátkem role. */
    if (!has_strokes && g_mz1p16.dropped == 0 && ImGui::GetContentRegionAvail().y >= ui_px(PLOTTER_EMPTY_MIN_H))
    {
        /* otevřené okno = připojený plotter (S12 Z2): zvláštní text pro odpojený plotter zanikl,
         * stav mezi otevřením a připojením (nebo odmítnuté připojení) říká stavový řádek */
        ui_empty_state(ICON_LC_PEN_TOOL, _("The paper is empty"),
                       _("Print from a program, or press Self-test to draw the character set in four colors."), NULL);
    }
    return drawn;
}

/**
 * @brief Vyrenderuje kresbu do RGBA bufferu (pro export PNG).
 *
 * Výřez podle rozsahu tahů (X i Y), 3 px na krok, okraj 12 px, pozadí
 * F6F6F6, štětec 2 x 2 px (Bresenham); náhled kreslí celou šířku papíru,
 * export jen kresbu.
 *
 * @param out_w Výstup: šířka výsledku (px).
 * @param out_h Výstup: výška výsledku (px).
 * @return Nově alokovaný RGBA buffer (w * h * 4), nebo NULL (prázdná kresba).
 *         Volající uvolní přes g_free().
 * @pre Volající drží mz1p16_emu_lock().
 */
static uint8_t *plotter_render_to_rgba(uint32_t *out_w, uint32_t *out_h)
{
    uint32_t n = g_mz1p16.n_strokes;
    if (n == 0) return NULL;

    int32_t minx = g_mz1p16.strokes[0].x0, maxx = g_mz1p16.strokes[0].x0;
    int32_t miny = g_mz1p16.strokes[0].y0, maxy = g_mz1p16.strokes[0].y0;
    for (uint32_t i = 0; i < n; i++)
    {
        const st_MZ1P16_Stroke *s = &g_mz1p16.strokes[i];
        int32_t xs[2] = { s->x0, s->x1 };
        int32_t ys[2] = { s->y0, s->y1 };
        for (int k = 0; k < 2; k++)
        {
            if (xs[k] < minx) minx = xs[k];
            if (xs[k] > maxx) maxx = xs[k];
            if (ys[k] < miny) miny = ys[k];
            if (ys[k] > maxy) maxy = ys[k];
        }
    }

    const float scale = 3.0f;   /* px na krok */
    const int margin = 12;
    int span_x = maxx - minx + 1, span_y = maxy - miny + 1;
    int W = (int)(span_x * scale) + 2 * margin;
    int H = (int)(span_y * scale) + 2 * margin;
    if (W < 32) W = 32;
    if (H < 32) H = 32;

    uint8_t *rgba = (uint8_t *)g_malloc0((size_t)W * H * 4);
    if (!rgba) return NULL;
    /* Papírové pozadí (světle šedé). */
    for (size_t i = 0; i < (size_t)W * H; i++)
    {
        rgba[i * 4 + 0] = 0xF6;
        rgba[i * 4 + 1] = 0xF6;
        rgba[i * 4 + 2] = 0xF6;
        rgba[i * 4 + 3] = 0xFF;
    }

    /* Bresenham úsečka s tloušťkou 2 px (brush 2x2), barvy dle indexu. */
    auto put = [&](int x, int y, uint8_t r, uint8_t g, uint8_t b) {
        if (x < 0 || y < 0 || x >= W || y >= H) return;
        uint8_t *p = rgba + ((size_t)y * W + x) * 4;
        p[0] = r; p[1] = g; p[2] = b; p[3] = 0xFF;
    };
    auto line = [&](int x0, int y0, int x1, int y1, uint8_t r, uint8_t g, uint8_t b) {
        int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
        int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
        int err = dx + dy;
        for (;;)
        {
            put(x0, y0, r, g, b);
            put(x0 + 1, y0, r, g, b);
            put(x0, y0 + 1, r, g, b);
            put(x0 + 1, y0 + 1, r, g, b);
            if (x0 == x1 && y0 == y1) break;
            int e2 = 2 * err;
            if (e2 >= dy) { err += dy; x0 += sx; }
            if (e2 <= dx) { err += dx; y0 += sy; }
        }
    };

    for (uint32_t i = 0; i < n; i++)
    {
        const st_MZ1P16_Stroke *s = &g_mz1p16.strokes[i];
        ImU32 c = plotter_color_u32(s->color);
        uint8_t r = (uint8_t)(c & 0xFF);
        uint8_t g = (uint8_t)((c >> 8) & 0xFF);
        uint8_t b = (uint8_t)((c >> 16) & 0xFF);
        int ax = margin + (int)((s->x0 - minx) * scale);
        int ay = margin + (int)((s->y0 - miny) * scale);
        int bx = margin + (int)((s->x1 - minx) * scale);
        int by = margin + (int)((s->y1 - miny) * scale);
        line(ax, ay, bx, by, r, g, b);
    }

    *out_w = (uint32_t)W;
    *out_h = (uint32_t)H;
    return rgba;
}

/**
 * @brief Připraví modál Save Failed: příčina, soubor a systémová chyba.
 * @param cause  Přeložená věta příčiny.
 * @param path   Cílový soubor (UTF-8).
 * @param err_no errno operace; 0 = bez systémové chyby ("-").
 * @post s_pw.error_open je true, s_pw.error_text popisuje chybu.
 */
static void plotter_save_error(const char *cause, const char *path, int err_no)
{
    char file_line[400];
    snprintf(file_line, sizeof(file_line), _("File: %s"), path);
    char sys_line[200];
    snprintf(sys_line, sizeof(sys_line), _("System error: %s"), err_no ? g_strerror(err_no) : "-");
    snprintf(s_pw.error_text, sizeof(s_pw.error_text), "%s\n\n%s\n%s", cause, file_line, sys_line);
    s_pw.error_open = true;
}

/**
 * @brief Uloží kresbu do PNG a ohlásí výsledek (V249).
 *
 * Kresbu vyrenderuje pod zámkem plotteru (emu vlákno mezitím nepřidá
 * tah), zakóduje PNG a zapíše ho (g_fopen(): cesta v UTF-8 i na Windows).
 * Úspěch ukáže stavový řádek (jméno souboru), chybu modál Save Failed
 * s příčinou podle kroku: prázdná kresba, kódování PNG, otevření, zápis,
 * zavření souboru.
 *
 * @param path Cílový soubor (UTF-8, z dialogu); NULL nebo prázdná = nic.
 * @return true = soubor je zapsaný celý.
 * @pre UI vlákno; volající NEdrží mz1p16_emu_lock().
 * @post Buď stavový řádek hlásí uložení, nebo je otevřený modál Save Failed.
 */
static bool plotter_save_png(const char *path)
{
    if (!path || !path[0]) return false;
    uint32_t w = 0, h = 0;
    mz1p16_emu_lock();
    uint8_t *rgba = plotter_render_to_rgba(&w, &h);
    mz1p16_emu_unlock();
    if (!rgba)
    {
        plotter_save_error(_("Nothing is drawn yet; there is nothing to save."), path, 0);
        return false;
    }
    size_t png_len = 0;
    uint8_t *png = png_encode_rgba(rgba, w, h, &png_len);
    g_free(rgba);
    if (!png || png_len == 0)
    {
        if (png) g_free(png);
        plotter_save_error(_("The PNG image could not be created."), path, 0);
        return false;
    }
    errno = 0;
    FILE *f = g_fopen(path, "wb");
    if (!f)
    {
        const int e = errno;
        g_free(png);
        plotter_save_error(_("Cannot open the file for writing."), path, e);
        return false;
    }
    errno = 0;
    const size_t wr = fwrite(png, 1, png_len, f);
    const int e_write = errno;
    g_free(png);
    if (wr != png_len)
    {
        fclose(f);
        plotter_save_error(_("Writing to the file failed; the file may be incomplete."), path, e_write);
        return false;
    }
    errno = 0;
    if (fclose(f) != 0)
    {
        plotter_save_error(_("Closing the file failed; the data may not be complete on the disk."), path, errno);
        return false;
    }
    gchar *base = g_path_get_basename(path);
    plotter_status_set(UI_STATUS_OK, _("Saved to %s"), base);
    g_free(base);
    return true;
}

/**
 * @brief Otevře souborový dialog Save... (IGFD) pro export kresby do PNG.
 *
 * Dialog je modální, s dotazem na přepsání existujícího souboru (vnořený
 * v dialogu, S6), výchozí jméno plotter.png, adresář podle kategorie
 * výstupu plotteru (BASEUI_FCHOOSER_CAT_PLOTTER). Kreslí ho
 * plotter_render_dialogs() přes ui_file_dialog_display() (V255).
 */
static void plotter_open_save_dialog(void)
{
    IGFD::FileDialogConfig config;
    config.path = ".";
    config.fileName = _("plotter.png");
    config.countSelectionMax = 1;
    config.flags = ImGuiFileDialogFlags_Modal | ImGuiFileDialogFlags_DontShowHiddenFiles | ImGuiFileDialogFlags_ShowDevicesButton |
                   ImGuiFileDialogFlags_ConfirmOverwrite;
    imgui_filechooser_prepare_config(BASEUI_FCHOOSER_CAT_PLOTTER, config);
    ImGuiFileDialog::Instance()->OpenDialog(PLOTTER_SAVE_KEY, _("Save plotter drawing"), ".png", config);
}

/**
 * @brief Mezera mezi skupinami lišty (UI_TOOLBAR_GROUP_GAP): prázdný prvek lišty nulové šířky.
 * @pre Mezi ui_toolbar_begin() a ui_toolbar_end().
 */
static void plotter_toolbar_group_gap(void)
{
    ui_toolbar_item();
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
}

/**
 * @brief Výchozí šířka okna (logické px): PLOTTER_WIN_W, nebo víc, když se lišta v přeloženém jazyce nevejde.
 *
 * Sečte plné šířky prvků lišty tak, jak je kreslí plotter_render_toolbar()
 * (tlačítka s ikonou, mezery UI_ROW_GAP, mezera skupin, popisek Zoom
 * písmem UI_FONT_SMALL, posuvník PLOTTER_ZOOM_W, přepínač Show carriage
 * s popiskem) a okraje okna. Bez toho by se v delším jazyce (de, cs)
 * přepínač Show carriage při prvním otevření zúžil na ikonu nebo uřízl.
 * Uplatní se jen u okna bez uložené velikosti (ui_window_begin()).
 *
 * @return Šířka v logických px, nejméně PLOTTER_WIN_W.
 * @pre UI vlákno, uvnitř snímku ImGui (měří text aktuálním písmem).
 */
static float plotter_default_width(void)
{
    float w = ui_button_icon_fit_width(_L("Save..."), ICON_LC_DOWNLOAD);
    w += ui_button_icon_fit_width(_L("Clear paper"), ICON_LC_ERASER);
    w += ui_button_icon_fit_width(_L("Reset"), ICON_LC_ROTATE_CCW);
    w += ui_button_icon_fit_width(_L("Paper feed"), ICON_LC_ARROW_UP_FROM_LINE);
    w += ui_button_icon_fit_width(_L("Self-test"), ICON_LC_PEN);
    w += 5.0f * ui_px(UI_ROW_GAP); /* 6 prvků levé skupiny včetně prázdného prvku mezery skupin */
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    const float zoom_text = ceilf(ImGui::CalcTextSize(_("Zoom")).x);
    ImGui::PopFont();
    w += ui_px(UI_TOOLBAR_GROUP_GAP) + zoom_text + ui_px(UI_ROW_GAP) + ui_px(PLOTTER_ZOOM_W) + ui_px(UI_ROW_GAP);
    w += ui_button_icon_fit_width(_L("Show carriage"), ICON_LC_CROSSHAIR);
    const ImGuiStyle &st = ImGui::GetStyle();
    w += 2.0f * (st.WindowPadding.x + st.WindowBorderSize);
    const float scale = ui_scale_get();
    const float logical = (scale > 0.0f) ? ceilf(w / scale) + 1.0f : PLOTTER_WIN_W;
    return (logical > PLOTTER_WIN_W) ? logical : PLOTTER_WIN_W;
}

/**
 * @brief Zařadí kreslicí self-test plotteru a zapomene držení Paper feed (self-test ho na konci uvolní sám).
 * @post Ve frontě zásahů plotteru je self-test (mz1p16_request_selftest()); kresba se při něm smaže.
 */
static void plotter_run_selftest(void)
{
    mz1p16_request_selftest();
    s_pw.paper_feed_held = false;
}

/**
 * @brief Lišta okna: Save..., Clear paper | Reset, Paper feed, Self-test; vpravo Zoom a Show carriage.
 *
 * @param n_strokes Počet tahů (Save... jen s kresbou, Clear paper a Self-test s kresbou se zeptají).
 * @param dropped   Počet zahozených tahů (kresba, která se do bufferu nevešla, je také kresba).
 * @post Tlačítka zařadila zásahy plotteru (mz1p16_request.h) nebo otevřela dialog či dotaz.
 */
static void plotter_render_toolbar(uint32_t n_strokes, uint32_t dropped)
{
    ui_toolbar_begin("plotter_toolbar");

    const bool has_drawing = (n_strokes > 0);
    if (ui_toolbar_button(_L("Save..."), ICON_LC_DOWNLOAD, has_drawing,
                          has_drawing ? _("Save the drawing as a PNG image") : _("Nothing is drawn yet; there is nothing to save.")))
        plotter_open_save_dialog();
    ui_test_mark("plotter.save");

    /* Clear paper = smaže kresbu A resetuje plotter (vozík domů); samotný Reset papír nemaže. */
    if (ui_toolbar_button(_L("Clear paper"), ICON_LC_ERASER, true, _("Clear the drawing and reset the plotter (plain RESET keeps the paper)")))
    {
        if (has_drawing || dropped > 0)
            s_pw.confirm_clear = true;
        else
            mz1p16_request_reset(true);
    }
    ui_test_mark("plotter.clear");

    plotter_toolbar_group_gap();

    /* Fyzická tlačítka plotteru. RESET = reset jádra 8050 a mechaniky, papír zůstává. */
    if (ui_toolbar_button(_L("Reset"), ICON_LC_ROTATE_CCW, true, _("Reset the plotter; the drawing stays on the paper")))
        mz1p16_request_reset(false);
    ui_test_mark("plotter.reset");

    /* Paper feed = tlačítko s držením: posunuje papír, dokud je stisknuté (T1=0). */
    (void)ui_toolbar_button(_L("Paper feed"), ICON_LC_ARROW_UP_FROM_LINE, true, _("Hold to feed paper"));
    {
        const bool feed_held = ImGui::IsItemActive();
        ui_test_mark("plotter.feed");
        if (feed_held != s_pw.paper_feed_held)
        {
            s_pw.paper_feed_held = feed_held;
            /* přes emu vlákno (mz1p16_request.h), při replay odmítnuto */
            mz1p16_request_paper_feed(feed_held);
        }
    }

    /* HW postup self-testu: PAPER FEED držet + RESET -> znaková sada 4 barvami; self-test PAPER FEED na konci uvolní.
     * Self-test kresbu smaže (mz1p16_emu_run_drawing_selftest()), s kresbou se proto zeptá jako Clear paper. */
    if (ui_toolbar_button(_L("Self-test"), ICON_LC_PEN, true,
                          _("Run the drawing self-test: a reset with PAPER FEED held writes the character set in 4 colors")))
    {
        if (has_drawing || dropped > 0)
            s_pw.confirm_selftest = true;
        else
            plotter_run_selftest();
    }
    ui_test_mark("plotter.selftest");

    ui_toolbar_right();
    ui_toolbar_text(_("Zoom"));
    ui_toolbar_item();
    ImGui::SetNextItemWidth(ui_px(PLOTTER_ZOOM_W));
    /* TRANSLATORS: hodnota zoomu náhledu plotteru, pixely na jeden krok motoru */
    (void)ui_slider_float("##plotter_zoom", &s_pw.zoom, PLOTTER_ZOOM_MIN, PLOTTER_ZOOM_MAX, _("%.2f px/step"), PLOTTER_ZOOM_DEFAULT);
    ui_tooltip(_("Preview scale: pixels per motor step"));
    ui_test_mark("plotter.zoom");

    bool carriage = (s_pw.show_carriage != 0);
    if (ui_toolbar_toggle(_L("Show carriage"), ICON_LC_CROSSHAIR, &carriage, _("Live marker at the current pen/carriage position")))
        s_pw.show_carriage = carriage ? 1 : 0;
    ui_test_mark("plotter.carriage");

    ui_toolbar_end();
}

/**
 * @brief Stavový řádek: kontrolka a připojení (nebo výsledek uložení), vpravo poloha, barva, pero, Busy / Idle a tahy.
 *
 * Kontrolka: připojený plotter v klidu zelená, Busy (stav P1.4 hlášený
 * hostu) jantarová. Otevřené okno je připojený plotter; dutý kroužek
 * a Not connected jsou vidět jen mezi otevřením okna a provedením zásahu
 * emu vláknem, nebo když jádro připojení odmítlo (záznam nebo přehrávání vstupů). Vzorek barvy pera se kreslí do
 * mezery na začátku jména barvy v pravém textu (poloha z
 * ui_statusline_right_rect() a šířky předchozí části textu).
 *
 * @pre Volající drží mz1p16_emu_lock(); nad řádkem zbývá ui_statusline_height().
 */
static void plotter_render_statusline(void)
{
    const bool active = g_mz1p16.active;
    const bool busy = g_mz1p16.busy;
    const char *left = active ? _("Connected") : _("Not connected");
    en_UI_STATUS tone = UI_STATUS_IDLE;
    if (s_pw.status[0] && ImGui::GetTime() < s_pw.status_until)
    {
        left = s_pw.status;
        tone = s_pw.status_tone;
    }
    else
    {
        s_pw.status[0] = 0;
    }
    const en_UI_STATUS led = !active ? UI_STATUS_IDLE : (busy ? UI_STATUS_WARN : UI_STATUS_OK);

    /* mezera pro vzorek barvy: tolik mezer písma řádku, kolik zabere vzorek s odstupem */
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    const float space_w = ImGui::CalcTextSize(" ").x;
    const float sw = ui_px(PLOTTER_SWATCH);
    /* + 1 mezera: při měřítku 75 % zaokrouhlení jinak nechá vzorek těsně u jména */
    int pad = (space_w > 0.0f) ? (int)ceilf((sw + ui_px(PLOTTER_SWATCH_GAP)) / space_w) + 1 : 5;
    if (pad > 16) pad = 16;
    char coords[96];
    char x_txt[40], y_txt[40];
    snprintf(x_txt, sizeof(x_txt), _("X: %ld"), (long)g_mz1p16.sx.pos);
    snprintf(y_txt, sizeof(y_txt), _("Y: %ld"), (long)g_mz1p16.sy.pos);
    snprintf(coords, sizeof(coords), "%s  %s   ", x_txt, y_txt);
    char strokes[96];
    snprintf(strokes, sizeof(strokes), _("Strokes: %u"), g_mz1p16.n_strokes);
    char dropped[64] = "";
    if (g_mz1p16.dropped > 0) snprintf(dropped, sizeof(dropped), _("(dropped %u)"), g_mz1p16.dropped);
    char right[384];
    snprintf(right, sizeof(right), "%s%*s%s   %s   %s   %s%s%s", coords, pad, "", plotter_color_name(g_mz1p16.color),
             g_mz1p16.pen_down ? _("Pen down") : _("Pen up"), busy ? _("Busy") : _("Idle"), strokes, dropped[0] ? " " : "", dropped);
    const float prefix_w = ImGui::CalcTextSize(coords).x;
    const float fs = ImGui::GetFontSize();
    ImGui::PopFont();

    ui_statusline_led(led, left, tone, right);
    ui_test_mark("plotter.status");

    const ImVec4 rr = ui_statusline_right_rect();
    if (rr.z > rr.x)
    {
        const float x = floorf(rr.x + prefix_w);
        const float y = floorf(rr.y + (rr.w - rr.y - fs) * 0.5f + (fs - sw) * 0.5f);
        ImDrawList *dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(ImVec2(x, y), ImVec2(x + sw, y + sw), plotter_color_u32(g_mz1p16.color));
        dl->AddRect(ImVec2(x, y), ImVec2(x + sw, y + sw), ui_col(UI_COL_BORDER_STRONG), 0.0f, 0, ui_border_px());
    }
}

/**
 * @brief Dotazy Clear Paper? a Run Self-test?, souborový dialog Save... a modál Save Failed.
 * @pre Uvnitř okna plotteru; volající NEdrží mz1p16_emu_lock() (uložení si ho bere samo).
 */
static void plotter_render_dialogs(void)
{
    if (ui_confirm_modal("plotter_confirm_clear", &s_pw.confirm_clear, _("Clear Paper?"),
                         _("The drawing is deleted and the plotter is reset. The drawing cannot be restored; save it first if you need it."),
                         _L("Clear Paper"), true) == 1)
        mz1p16_request_reset(true);

    if (ui_confirm_modal("plotter_confirm_selftest", &s_pw.confirm_selftest, _("Run Self-test?"),
                         _("The self-test deletes the drawing and draws the character set in four colors. The drawing cannot be "
                           "restored; save it first if you need it."),
                         _L("Run Self-test"), true) == 1)
        plotter_run_selftest();

    if (ui_file_dialog_display(PLOTTER_SAVE_KEY))
    {
        if (ImGuiFileDialog::Instance()->IsOk())
        {
            const std::string path = ImGuiFileDialog::Instance()->GetFilePathName();
            (void)plotter_save_png(path.c_str());
        }
        ImGuiFileDialog::Instance()->Close();
    }

    (void)ui_message_modal("plotter_save_error", &s_pw.error_open, _("Save Failed"), s_pw.error_text);
}

#endif /* (MZARCH == 800) || (MZARCH == 1500) */

#if (MZARCH == 800) || (MZARCH == 1500)
/**
 * @brief Hlídání vztahu okno <-> připojení plotteru (jen UI vlákno).
 *
 * Invariant: `requested` je -1, nebo stav připojení (0 / 1), který okno
 * zařadilo emu vláknu a jádro ho ještě nemá; dokud platí, týž zásah se
 * znovu nezařadí.
 */
static struct
{
    int seen_active; /**< Připojení v jádře v minulém snímku (0 / 1); -1 = první snímek po startu. */
    int requested;   /**< Zařazený a dosud neprovedený stav připojení (0 / 1); -1 = žádný. */
} s_conn = { -1, -1 };

/**
 * @brief Udrží v GUI rovnost "okno otevřené = plotter připojený" (S12 Z2).
 *
 * - První snímek po startu: plotter zapnutý volbou --mz1p16 nebo klíčem INI
 *   [MZ1P16] active okno otevře (připojení se neztratí; dřív ho zavřené
 *   okno hned odpojilo, V248).
 * - Otevření okna zařadí připojení, zavření odpojení
 *   (mz1p16_request_set_active(); provede emu vlákno). Zásah se zařadí
 *   jednou; odmítnutý zásah (běží záznam nebo přehrávání vstupů, hlásí
 *   okno zpráv) se neopakuje a okno pak ukazuje Not connected.
 * - Změna připojení mimo okno (jádro bez zásahu okna) okno otevře nebo zavře.
 *
 * V režimu --headless se okno nekreslí a tato funkce se nevolá: připojení
 * tam určuje jen start (volba, INI).
 *
 * @param p_open Viditelnost okna; NULL = okno bez křížku (bere se jako otevřené, nemění se).
 * @return true = okno je po srovnání otevřené.
 * @pre UI vlákno; volá se každý snímek, i se zavřeným oknem.
 * @post Může změnit *p_open a zařadit zásah emu vláknu.
 */
static bool plotter_sync_connection(bool *p_open)
{
    const bool active = mz1p16_emu_get_active();
    bool open_now = (p_open == NULL) || *p_open;
    if (p_open)
    {
        if (s_conn.seen_active < 0)
        {
            /* start: plotter zapnutý volbou nebo INI otevře okno */
            if (active) open_now = *p_open = true;
        }
        else if ((int)active != s_conn.seen_active && s_conn.requested != (int)active)
        {
            /* připojení se změnilo mimo okno: okno ho následuje */
            open_now = *p_open = active;
        }
    }
    if (open_now == active)
    {
        s_conn.requested = -1;
    }
    else if (s_conn.requested != (int)open_now)
    {
        mz1p16_request_set_active(open_now);
        s_conn.requested = (int)open_now;
    }
    s_conn.seen_active = (int)active;
    return open_now;
}
#endif /* (MZARCH == 800) || (MZARCH == 1500) */

extern "C" void imgui_plotter_window(bool *p_open)
{
#if (MZARCH == 800) || (MZARCH == 1500)
    /* V GUI je okno připojením plotteru: otevření připojí, zavření odpojí,
     * plotter zapnutý při startu okno otevře (plotter_sync_connection()). */
    const bool open_now = plotter_sync_connection(p_open);
    if (!open_now)
    {
        /* zavřené okno nedrží Paper feed */
        if (s_pw.paper_feed_held)
        {
            s_pw.paper_feed_held = false;
            mz1p16_request_paper_feed(false);
        }
        return;
    }
    if (!(s_pw.zoom >= PLOTTER_ZOOM_MIN)) s_pw.zoom = PLOTTER_ZOOM_MIN; /* i NaN */
    if (s_pw.zoom > PLOTTER_ZOOM_MAX) s_pw.zoom = PLOTTER_ZOOM_MAX;

    /* výchozí šířka podle přeložené lišty (jen pro okno bez uložené velikosti, ImGuiCond_FirstUseEver) */
    const st_UI_WINDOW_SPEC win_spec = { _("Plotter MZ-1P16"), "Plotter MZ-1P16##Plotter MZ-1P16", plotter_default_width(), PLOTTER_WIN_H,
                                         PLOTTER_WIN_MIN_W, PLOTTER_WIN_MIN_H, ImGuiWindowFlags_NoCollapse, UI_WINDOW_PLACE_PORTRAIT,
                                         UI_WINDOW_KIND_TOOL };
    if (!ui_window_begin(&win_spec, p_open))
    {
        ui_window_end();
        return;
    }
    /* Esc zavře okno (ne pod dotazem, dialogem ani při psaní hodnoty zoomu); zavření plotter odpojí jako křížek
     * (příští snímek, plotter_sync_connection()). */
    if (ui_window_escape_pressed())
    {
        if (p_open) *p_open = false;
        ui_window_end();
        return;
    }

    mz1p16_emu_lock();
    const uint32_t n_strokes = g_mz1p16.n_strokes;
    const uint32_t n_dropped = g_mz1p16.dropped;
    mz1p16_emu_unlock();

    plotter_render_toolbar(n_strokes, n_dropped);

    /* Serializace čtení stavu plotteru (buffer tahů a pole stavového řádku)
     * proti emu vláknu, které jádro 8050 současně krokuje. Tlačítka výše
     * zamykají uvnitř (fronta zásahů); tady se jen čte a nic uvnitř nesmí
     * volat zamykající funkce mz1p16_emu_*. */
    mz1p16_emu_lock();
    const bool active = g_mz1p16.active;

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ui_col(UI_COL_CARD));
    ImGui::PushStyleColor(ImGuiCol_Border, ui_col(UI_COL_BORDER));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, ui_px(UI_RADIUS_CONTROL));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ui_px2(PLOTTER_CANVAS_PAD, PLOTTER_CANVAS_PAD));
    const bool canvas = ImGui::BeginChild("##plotter_canvas", ImVec2(0.0f, -ui_statusline_height()), ImGuiChildFlags_Borders,
                                          ImGuiWindowFlags_HorizontalScrollbar);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
    if (canvas)
        s_pw.drawn = plotter_render_preview(active);
    ImGui::EndChild();
    ui_test_mark("plotter.canvas");

    plotter_render_statusline();
    mz1p16_emu_unlock();

    plotter_render_dialogs();

    ui_window_end();
#else
    (void)p_open;
#endif
}

extern "C" void plotter_window_register_persistence(void *cmod_void)
{
#if (MZARCH == 800) || (MZARCH == 1500)
    if (!cmod_void) return;
    st_CFGMODULE *cmod = (st_CFGMODULE *)cmod_void;
    CFGELM *elm = cfgmodule_register_new_element(cmod, (char *)"zoom", CFGENTYPE_FLOAT, (double)PLOTTER_ZOOM_DEFAULT,
                                                 (double)PLOTTER_ZOOM_MIN, (double)PLOTTER_ZOOM_MAX);
    cfgelement_set_handlers(elm, (void *)&s_pw.zoom, (void *)&s_pw.zoom);
    elm = cfgmodule_register_new_element(cmod, (char *)"show_carriage", CFGENTYPE_BOOL, 1);
    cfgelement_set_handlers(elm, (void *)&s_pw.show_carriage, (void *)&s_pw.show_carriage);
#else
    (void)cmod_void;
#endif
}

extern "C" void imgui_plotter_window_cfg_init(void)
{
#if (MZARCH == 800) || (MZARCH == 1500)
    if (s_pw.cfg_registered) return;
    s_pw.cfg_registered = true;
    CFGMOD *cmod = cfgroot_register_new_module(g_cfgmain, (char *)"PLOTTER_UI");
    if (!cmod) return; /* duplicitní modul: okno pojede bez persistence */
    cfgmodule_set_registration_owner(cmod, CFGOWNER_UI); /* sekce UI: háčky volá jen vlákno UI */
    plotter_window_register_persistence(cmod);
    cfgmodule_parse(cmod);
    cfgmodule_propagate(cmod);
#endif
}

extern "C" void plotter_window_test_request(en_PLOTTER_WINDOW_TEST_REQUEST what)
{
#if (MZARCH == 800) || (MZARCH == 1500)
    s_pw.confirm_clear = (what == PLOTTER_WINDOW_TEST_CONFIRM_CLEAR);
#else
    (void)what;
#endif
}

#if defined(MZTEST_HEADLESS) && ((MZARCH == 800) || (MZARCH == 1500))
extern "C" bool plotter_window_test_save_png(const char *path)
{
    s_pw.error_open = false;
    s_pw.status[0] = 0;
    return plotter_save_png(path);
}

extern "C" const char *plotter_window_test_status(void)
{
    return s_pw.status;
}

extern "C" bool plotter_window_test_error_open(void)
{
    return s_pw.error_open;
}

extern "C" const char *plotter_window_test_error_text(void)
{
    return s_pw.error_text;
}

extern "C" bool plotter_window_test_confirm_open(void)
{
    return s_pw.confirm_clear;
}

extern "C" bool plotter_window_test_confirm_selftest_open(void)
{
    return s_pw.confirm_selftest;
}

extern "C" float plotter_window_test_zoom(void)
{
    return s_pw.zoom;
}

extern "C" void plotter_window_test_set_zoom(float zoom)
{
    s_pw.zoom = zoom;
}

extern "C" bool plotter_window_test_show_carriage(void)
{
    return s_pw.show_carriage != 0;
}

extern "C" uint32_t plotter_window_test_drawn(void)
{
    return s_pw.drawn;
}

extern "C" void plotter_window_test_reset_connection(void)
{
    s_conn.seen_active = -1;
    s_conn.requested = -1;
}
#endif
