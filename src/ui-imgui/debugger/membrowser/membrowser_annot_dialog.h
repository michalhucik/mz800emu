/**
 * @file membrowser_annot_dialog.h
 * @brief Modál Add / Edit Annotation Memory Browseru a ukládání poznámek do souboru (V6).
 *
 * Drží žádost (request_open) a stav modálu. Modál patří instanci Memory
 * Browseru, která o něj požádala: kreslí ho jen její okno a středí se nad
 * ním. Formulář Address, Text (víceřádkové pole), Color tag; patička
 * Delete (jen u existující poznámky), Cancel, Save; Esc = Cancel.
 *
 * Modul zařizuje i načtení poznámek při startu a uložení při ukončení přes
 * relativní cestu "membrowser_annotations.txt" v pracovním adresáři
 * (obvykle adresář s mz800emu.exe); Save a Delete ukládají hned.
 *
 * Threading: UI-thread only.
 *
 * ----------------------------- License -------------------------------------
 *
 * GPL-3.0-or-later.
 *
 * ---------------------------------------------------------------------------
 */

#ifndef MEMBROWSER_ANNOT_DIALOG_H
#define MEMBROWSER_ANNOT_DIALOG_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif


/**
 * @brief Vyžádá otevření modálu poznámky bajtu (Add Annotation nebo Edit Annotation).
 *
 * Žádost spotřebuje jen membrowser_annot_dialog_render() téže instance.
 *
 * @param instance_idx  Instance, které modál patří.
 * @param region_kind   en_REGION_KIND.
 * @param region_sub_id Disambiguator.
 * @param addr          Offset (typicky pozice kurzoru).
 */
void membrowser_annot_dialog_request_open ( int instance_idx, int region_kind, int region_sub_id, uint32_t addr );


/**
 * @brief Kreslí modál poznámky instance (volá okno instance každý snímek).
 *
 * Spotřebuje žádost téže instance, předvyplní text a barvu existující
 * poznámky. Save poznámku uloží (i do souboru), Delete ji smaže (jen
 * u existující poznámky, dřív aktivní i u nové, V180), Cancel a Esc zavřou
 * bez změny; klávesu modál zamkne pro okno pod ním.
 *
 * @param instance_idx Instance, jejíž okno kreslí.
 * @param addr_digits  Počet hex číslic adresy v regionu (4, 6 nebo 8).
 * @pre Uvnitř okna instance.
 */
void membrowser_annot_dialog_render ( int instance_idx, int addr_digits );


/**
 * @brief Smaže poznámku bajtu a hned uloží soubor poznámek (Delete Annotation z nabídek).
 *
 * Neuložený soubor ohlásí stavový řádek okna.
 *
 * @param instance_idx  Instance okna, která mazání vyvolala.
 * @param region_kind   en_REGION_KIND.
 * @param region_sub_id Disambiguator.
 * @param addr          Offset.
 */
void membrowser_annot_dialog_delete_at ( int instance_idx, int region_kind, int region_sub_id, uint32_t addr );


/**
 * @brief Instance zaniká (okno #2 až #5 zavřené): zahodí její žádost a modál.
 * @param instance_idx Index instance.
 */
void membrowser_annot_dialog_instance_closed ( int instance_idx );


/**
 * @brief Volá se na startu - načte persist file.
 *
 * Idempotentní - opakované volání reset + reload.
 */
void membrowser_annot_dialog_load_on_startup ( void );


/**
 * @brief Volá se při shutdown - uloží persist file.
 */
void membrowser_annot_dialog_save_on_shutdown ( void );


#ifdef __cplusplus
}
#endif

#endif /* MEMBROWSER_ANNOT_DIALOG_H */
