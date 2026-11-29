/**
 * @file psg_wave_draw.h
 * @brief Debugger: sdílená kresba schématu průběhu kanálu PSG SN76489 (okna PSG State a PSG Audio Scope).
 *
 * Schéma ukazuje SOUČASNÉ nastavení kanálu, ne záznam zvuku: tón jako
 * obdélník se střídou 50 % (pevně PSG_WAVE_TONE_PERIODS period bez ohledu
 * na frekvenci), šum jako pevný pseudonáhodný vzor, dělič 1 jako stálou
 * úroveň 0,49 výchylky (AUDIO_LEVEL_HALF_FACTOR) s popiskem "DC", útlum 15
 * jako čáru uprostřed s popiskem "silent". Amplituda je lineárně
 * (15 - útlum) / 15 (ne v dB). Popisek leží vlevo nahoře a čára ho nikdy
 * nepřeškrtne: v nízké ploše, kde by se čára popisku dotkla, začíná až za
 * ním.
 *
 * Barvy plochy, okraje a popisků jsou tokeny UI (ui_tokens.h); barvu
 * průběhu volí okno (PSG State akcent, PSG Audio Scope barvu kanálu).
 *
 * Jen C++ (ImDrawList). Kompiluje se jen při HAVE_PSG >= 1 (MZ-700 PSG nemá).
 *
 * License: GPLv3.
 */

#ifndef PSG_WAVE_DRAW_H
#define PSG_WAVE_DRAW_H

#include "libs/imgui/imgui.h"
#include "mzarch/mzarch_config.h"

#if HAVE_PSG >= 1

/* glib dřív než psg.h v bloku extern "C" (glib má šablony C++, které C linkage nesnesou) */
#include <glib.h>

extern "C"
{
#include "hw-generic/psg/psg.h"
}

/** @brief Počet period obdélníku ve schématu tónového kanálu (pevně, schéma není časová osa). */
#define PSG_WAVE_TONE_PERIODS 4

/**
 * @brief Stav kanálu, který schéma kreslí.
 *
 * Invarianty: `attn` 0 až 15, `divider` 0 až 1023 (u šumu se nepoužívá).
 */
typedef struct st_PSG_WAVE_STATE
{
    bool has_data;      /**< false = stav není znám (okno ještě nevzorkovalo): jen plocha a popisek "no data". */
    en_PSG_CHTYPE type; /**< Tón, nebo šum. */
    unsigned attn;      /**< Útlum 0 (nejhlasitější) až 15 (ticho). */
    unsigned divider;   /**< Dělič tónu (0 se chová jako 1024, 1 = stálá úroveň). */
} st_PSG_WAVE_STATE;

/**
 * @brief Nakreslí schéma průběhu kanálu do obdélníku.
 *
 * Plocha UI_COL_PANEL s okrajem UI_COL_BORDER (zaoblení 2 logické px),
 * popisky písmem UI_BIT_CAPTION_FONT ("silent" a "no data" barvou
 * UI_COL_MUTED, "DC" barvou průběhu). Vodorovné čáry končí ui_px(6) od
 * okraje plochy.
 *
 * @param dl       Seznam kreslení (okna, do kterého se kreslí); nesmí být NULL.
 * @param p0       Levý horní roh plochy v px obrazovky.
 * @param p1       Pravý dolní roh plochy v px obrazovky.
 * @param st       Stav kanálu; nesmí být NULL.
 * @param seed     Semínko vzoru šumu (liší se podle čipu a kanálu, aby vzory nebyly stejné; v čase stálé).
 * @param wave_col Barva průběhu (ImU32, už převedená přes ui_col()).
 * @pre UI vlákno, uvnitř okna ImGui (popisek se měří písmem okna).
 * @post Do @p dl přibyla kresba; stav ImGui (písmo, kurzor) se nemění.
 */
void psg_wave_draw(ImDrawList *dl, ImVec2 p0, ImVec2 p1, const st_PSG_WAVE_STATE *st, unsigned seed, ImU32 wave_col);

#endif /* HAVE_PSG >= 1 */

#endif /* PSG_WAVE_DRAW_H */
