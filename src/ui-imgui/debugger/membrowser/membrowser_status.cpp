/**
 * @file membrowser_status.cpp
 * @brief Hláška stavového řádku Memory Browseru, jedna pro každou instanci - implementace.
 *
 * ----------------------------- License -------------------------------------
 *
 * GPL-3.0-or-later.
 *
 * ---------------------------------------------------------------------------
 */

#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include "membrowser_status.h"
#include "membrowser_state.h"

#include "libs/imgui/imgui.h"

#include <cstdio>


/**
 * @brief Hláška jedné instance.
 *
 * Invariant: src == MB_STATUS_SRC_NONE, právě když instance hlášku nemá
 * (text je pak prázdný).
 */
struct MbStatusMsg
{
    en_MB_STATUS_SRC src;                  /**< Zdroj; MB_STATUS_SRC_NONE = žádná hláška. */
    en_UI_STATUS tone;                     /**< Barva ve stavovém řádku. */
    double time;                           /**< ImGui::GetTime() při nastavení. */
    char text[MEMBROWSER_STATUS_TEXT_MAX]; /**< Přeložený text. */
};

/** @brief Hlášky instancí (index = instance_idx). */
static MbStatusMsg s_msg[MB_INSTANCE_COUNT];


/**
 * @brief Zkontroluje index instance.
 * @param idx Index.
 * @return true = 0 až MB_INSTANCE_COUNT - 1.
 */
static bool status_idx_ok ( int idx )
{
    return idx >= 0 && idx < MB_INSTANCE_COUNT;
}


extern "C" void membrowser_status_set ( int instance_idx, en_MB_STATUS_SRC src, en_UI_STATUS tone, const char *text )
{
    if ( !status_idx_ok ( instance_idx ) ) return;
    MbStatusMsg *m = &s_msg[instance_idx];
    if ( !text || !*text || src == MB_STATUS_SRC_NONE ) {
        m->src = MB_STATUS_SRC_NONE;
        m->text[0] = '\0';
        return;
    }
    std::snprintf ( m->text, sizeof ( m->text ), "%s", text );
    m->src = src;
    m->tone = tone;
    m->time = ImGui::GetTime ( );
}


extern "C" const char *membrowser_status_get ( int instance_idx, en_MB_STATUS_SRC *src, en_UI_STATUS *tone )
{
    if ( src ) *src = MB_STATUS_SRC_NONE;
    if ( tone ) *tone = UI_STATUS_IDLE;
    if ( !status_idx_ok ( instance_idx ) ) return NULL;
    MbStatusMsg *m = &s_msg[instance_idx];
    if ( m->src == MB_STATUS_SRC_NONE ) return NULL;
    const double now = ImGui::GetTime ( );
    /* čas jiného kontextu ImGui (testy) začíná od nuly: hláška z budoucnosti je stará */
    if ( now < m->time || now - m->time >= MEMBROWSER_STATUS_MESSAGE_SECONDS ) {
        m->src = MB_STATUS_SRC_NONE;
        m->text[0] = '\0';
        return NULL;
    }
    if ( src ) *src = m->src;
    if ( tone ) *tone = m->tone;
    return m->text;
}


extern "C" const char *membrowser_status_get_from ( int instance_idx, en_MB_STATUS_SRC src )
{
    en_MB_STATUS_SRC cur = MB_STATUS_SRC_NONE;
    const char *text = membrowser_status_get ( instance_idx, &cur, NULL );
    return ( text && cur == src ) ? text : NULL;
}


extern "C" void membrowser_status_clear ( int instance_idx, en_MB_STATUS_SRC src )
{
    if ( !status_idx_ok ( instance_idx ) ) return;
    MbStatusMsg *m = &s_msg[instance_idx];
    if ( src != MB_STATUS_SRC_NONE && m->src != src ) return;
    m->src = MB_STATUS_SRC_NONE;
    m->text[0] = '\0';
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
