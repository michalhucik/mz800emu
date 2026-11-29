/**
 * @file membrowser_fill_dialog.h
 * @brief Fill dialog + undo/redo akce - ImGui modal + dispatch (V6).
 *
 * Drží globální "pending fill request" a renderuje modální popup pro
 * konfiguraci fill operace nad aktuálním regionem. Také implementuje
 * undo/redo dispatch (write zpět z @ref membrowser_undo + opačný push do
 * druhého stacku).
 *
 * Lifetime: globální singletony - pending request je per-process scalar,
 * žádná per-instance state (uživatel typicky pracuje s jedním fill dialogem
 * najednou). Modal se renderuje vždy v rámci posledního aktivního mb okna.
 *
 * Threading: UI-thread only.
 *
 * ----------------------------- License -------------------------------------
 *
 * GPL-3.0-or-later.
 *
 * ---------------------------------------------------------------------------
 */

#ifndef MEMBROWSER_FILL_DIALOG_H
#define MEMBROWSER_FILL_DIALOG_H

#include <stdint.h>
#include <stdbool.h>

#include "hex_view_backend.h"

#ifdef __cplusplus
extern "C" {
#endif


/**
 * @brief Vyžádá otevření modálu Fill Memory pro region instance a počáteční adresu.
 *
 * Volá se z nabídky Edit okna a z nabídky řádku hex pohledu. Žádost
 * spotřebuje jen membrowser_fill_dialog_render() téže instance (dřív první
 * kreslená instance snímku, takže výplň šla do jejího regionu).
 *
 * @param instance_idx  Instance, které modál patří (kreslí ho její okno, výplň jde přes její backend).
 * @param region_kind   en_REGION_KIND regionu.
 * @param region_sub_id Disambiguator.
 * @param start_offset  Počáteční adresa (kurzor).
 * @param region_size   Velikost regionu v bajtech (strop délky výplně: do konce regionu).
 * @param region_name   Jméno regionu pro hlavičku modálu (kopíruje se); NULL = prázdné.
 */
void membrowser_fill_dialog_request_open ( int instance_idx, int region_kind, int region_sub_id, uint64_t start_offset,
                                            uint64_t region_size, const char *region_name );


/**
 * @brief Kreslí modál Fill Memory instance (volá okno instance každý snímek).
 *
 * Spotřebuje žádost téže instance (ImGui::OpenPopup()). Formulář: region,
 * počáteční adresa, režim, délka (1 až do konce regionu, nejvýš 16 MB),
 * podle režimu počáteční hodnota, semínko nebo vzor. Patička Cancel /
 * Apply; Enter = Apply, Esc = Cancel, klávesu modál zamkne pro okno pod
 * ním (ui_modal_consume_keys()). Chyba vzoru zůstane v patičce.
 *
 * @param be            Backend regionu instance (výplň a undo).
 * @param instance_idx  Instance, jejíž okno kreslí.
 * @pre Uvnitř okna instance (modál se středí nad ním).
 */
void membrowser_fill_dialog_render ( const st_HEX_VIEW_BACKEND *be,
                                      int instance_idx );


/**
 * @brief Instance zaniká (okno #2 až #5 zavřené): zahodí její žádost a modál.
 * @param instance_idx Index instance.
 */
void membrowser_fill_dialog_instance_closed ( int instance_idx );


/**
 * @brief Dispatch undo akce pro aktuální region.
 *
 * Pop top undo záznam, snapshot current bytes pro redo, write back undo bytes.
 * Po úspěšném undo navíc označí vrácený range bytů jako "recently edited"
 * pro vizuální badge v hex view (= "tento byte byl právě nedávno změněn").
 *
 * @param be            Aktuální hex view backend (NULL = no-op).
 * @param region_kind   en_REGION_KIND aktuálního regionu.
 * @param region_sub_id Disambiguator.
 * @param instance_idx  Memory Browser instance index (pro recently-edited
 *                      storage; -1 = neoznačovat).
 * @return true pokud bylo co undo, false pokud stack prázdný / chyba.
 */
bool membrowser_fill_dialog_do_undo ( const st_HEX_VIEW_BACKEND *be,
                                       int region_kind, int region_sub_id,
                                       int instance_idx );


/**
 * @brief Dispatch redo akce pro aktuální region (symetrické undo).
 *
 * @param be            Aktuální hex view backend.
 * @param region_kind   en_REGION_KIND aktuálního regionu.
 * @param region_sub_id Disambiguator.
 * @param instance_idx  Memory Browser instance index (pro recently-edited
 *                      mark; -1 = neoznačovat).
 * @return true pokud bylo co redo.
 */
bool membrowser_fill_dialog_do_redo ( const st_HEX_VIEW_BACKEND *be,
                                       int region_kind, int region_sub_id,
                                       int instance_idx );


/**
 * @brief Hláška posledního fill, undo nebo redo v instanci (přeložený text pro stavový řádek).
 *
 * Hlášku drží membrowser_status (jednu na instanci, nejvýš
 * MEMBROWSER_STATUS_MESSAGE_SECONDS); novější hláška instance (i chyba
 * editace hex pohledu nebo výsledek souboru) ji nahradí.
 *
 * @param instance_idx Index instance.
 * @return Text hlášky, nebo NULL (instance hlášku výplně nemá, vypršela, nahradila ji jiná).
 * @pre Uvnitř kontextu ImGui (čas).
 */
const char *membrowser_fill_dialog_last_status ( int instance_idx );


/**
 * @brief Smaže hlášku výplně, undo a redo instance (hlášky jiných zdrojů nechá).
 * @param instance_idx Index instance.
 */
void membrowser_fill_dialog_clear_status ( int instance_idx );


#ifdef __cplusplus
}
#endif

#endif /* MEMBROWSER_FILL_DIALOG_H */
