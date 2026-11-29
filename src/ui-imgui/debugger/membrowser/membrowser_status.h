/**
 * @file membrowser_status.h
 * @brief Hláška stavového řádku Memory Browseru, jedna pro každou instanci.
 *
 * Výsledek poslední akce okna (výplň, undo a redo, chyba zápisu bajtu,
 * načtení a uložení souboru) ukazuje stavový řádek té instance, ve které
 * akce proběhla. Dřív byly hlášky výplně a chyby editace společné všem pěti
 * instancím a chyby souborů měly vlastní okna (V176).
 *
 * Každá instance má jednu hlášku: novější nahradí starší (i jiného zdroje)
 * a hláška vyprší po MEMBROWSER_STATUS_MESSAGE_SECONDS.
 *
 * @par Vlákna
 * Jen UI vlákno, uvnitř kontextu ImGui (čas hlášky je ImGui::GetTime()).
 *
 * ----------------------------- License -------------------------------------
 *
 * GPL-3.0-or-later.
 *
 * ---------------------------------------------------------------------------
 */

#ifndef MEMBROWSER_STATUS_H
#define MEMBROWSER_STATUS_H

#include "ui-imgui/uikit/ui_widgets.h"

/**
 * @brief Jak dlouho (v s času ImGui) platí hláška stavového řádku Memory Browseru.
 *
 * Dřív hláška výplně a chyba editace zůstávaly do konce běhu (V175).
 * Hodnota je volba, ne měření.
 */
#define MEMBROWSER_STATUS_MESSAGE_SECONDS 5.0

/** @brief Největší délka hlášky včetně ukončovací nuly (delší se zkrátí). */
#define MEMBROWSER_STATUS_TEXT_MAX 256

/**
 * @brief Zdroj hlášky (kdo ji nastavil).
 */
typedef enum en_MB_STATUS_SRC
{
    MB_STATUS_SRC_NONE = 0, /**< Žádná hláška; v membrowser_status_clear() = hláška jakéhokoli zdroje. */
    MB_STATUS_SRC_FILL,     /**< Výplň (Fill), undo a redo (membrowser_fill_dialog.cpp). */
    MB_STATUS_SRC_EDIT,     /**< Chyba zápisu bajtu z hex pohledu (membrowser_hexview.cpp). */
    MB_STATUS_SRC_FILE      /**< Načtení a uložení souboru BIN (membrowser_fileio.cpp). */
} en_MB_STATUS_SRC;

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Nastaví hlášku instance.
 *
 * Nahradí dosavadní hlášku instance (i jiného zdroje) a začne její čas.
 *
 * @param instance_idx Index instance 0..MB_INSTANCE_COUNT-1; mimo rozsah = nic.
 * @param src          Zdroj hlášky (ne MB_STATUS_SRC_NONE).
 * @param tone         Barva hlášky ve stavovém řádku (UI_STATUS_OK zeleně, UI_STATUS_WARN jantarově,
 *                     UI_STATUS_ERROR červeně, UI_STATUS_IDLE vedlejší barvou).
 * @param text         Přeložený text; NULL = prázdný (hlášku smaže).
 * @pre Uvnitř kontextu ImGui.
 */
void membrowser_status_set ( int instance_idx, en_MB_STATUS_SRC src, en_UI_STATUS tone, const char *text );

/**
 * @brief Platná hláška instance.
 *
 * @param instance_idx Index instance.
 * @param[out] src     Zdroj hlášky; smí být NULL.
 * @param[out] tone    Barva hlášky; smí být NULL.
 * @return Text hlášky (vnitřní buffer, platí do další změny hlášky instance), nebo NULL,
 *         když instance hlášku nemá nebo vypršela.
 * @pre Uvnitř kontextu ImGui.
 * @post Vypršelá hláška je smazaná (i hláška z času jiného kontextu ImGui, čas tam začíná od nuly).
 */
const char *membrowser_status_get ( int instance_idx, en_MB_STATUS_SRC *src, en_UI_STATUS *tone );

/**
 * @brief Text platné hlášky instance, jen když ji nastavil daný zdroj.
 *
 * @param instance_idx Index instance.
 * @param src          Zdroj.
 * @return Text hlášky, nebo NULL (jiný zdroj, žádná hláška, vypršela).
 * @pre Uvnitř kontextu ImGui.
 */
const char *membrowser_status_get_from ( int instance_idx, en_MB_STATUS_SRC src );

/**
 * @brief Smaže hlášku instance.
 *
 * @param instance_idx Index instance; mimo rozsah = nic.
 * @param src          Smaže jen hlášku tohoto zdroje; MB_STATUS_SRC_NONE = hlášku jakéhokoli zdroje.
 */
void membrowser_status_clear ( int instance_idx, en_MB_STATUS_SRC src );

#ifdef __cplusplus
}
#endif

#endif /* MEMBROWSER_STATUS_H */
