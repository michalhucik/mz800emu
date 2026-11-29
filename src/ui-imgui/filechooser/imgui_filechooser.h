/**
 * @file imgui_filechooser.h
 * @brief Dialog pro výběr souboru nad ImGuiFileDialog (IGFD).
 *
 * Obsahuje backend pro baseui_filechooser a napojení všech IGFD dialogů
 * na paměť naposledy použitých adresářů (baseui_fchooser_lastdir.h):
 * výchozí adresář podle kategorie, skupina "Recent" a uživatelské záložky
 * v panelu Places.
 */

#ifndef IMGUI_FILECHOOSER_H
#define IMGUI_FILECHOOSER_H

#include <stdint.h>
#include <stdbool.h>
#include <glib.h>
#include "baseui/baseui_filechooser.h"

#ifdef __cplusplus
extern "C"
{
#endif

    /**
     * @brief Otevře IGFD dialog pro požadavek z baseui_filechooser.
     *
     * Výchozí umístění určí podle fch->category (viz
     * imgui_filechooser_prepare_config()). Je-li už jiný dialog otevřený,
     * nastaví stav BASEUI_FCHOOSER_STATE_CLOSED_ERROR a zavolá callback.
     * Volá-li ji kód okna nástroje v UI vlákně, zaznamená toto okno jako
     * hostitele (ui_dialog_host_capture()) a dialog se otevře nad ním;
     * z jiného vlákna nebo z hlavního okna na středu hlavního okna.
     * Vícenásobný výběr (IGFD countSelectionMax 0) dovolí jen dialog typu
     * BASEUI_FCHOOSER_TYPE_OPEN_FILES, ostatní typy jeden soubor.
     *
     * @param fch Požadavek; vlastní ho volající.
     */
    void imgui_filechooser_new(baseui_fchooser_t *fch);

    /**
     * @brief Ukončí otevřený dialog obalu: vyplní výsledek, zavře dialog a zavolá callback.
     *
     * Volá ji imgui_file_chooser_window(), když IGFD dialog skončí (OK, Cancel,
     * Esc); testy ji volají místo kliknutí na OK. Při @p ok vyplní
     * fch->selected_filePathName a fch->selected_path, u
     * BASEUI_FCHOOSER_TYPE_OPEN_FILES navíc fch->selected_paths v pořadí výběru
     * (IGFD::FileDialog::GetSelectionOrdered(); bez výběru jedna položka
     * z GetFilePathName()) a selected_filePathName je pak první položka. Stav
     * fch->state = BASEUI_FCHOOSER_STATE_CLOSED_OK / _CANCEL, probudí čekající
     * blokující variantu (fch->cond) a nakonec zavolá fch->cb (mimo zámek fch).
     * Uloží šířky panelů dialogu do imgui.ini.
     *
     * @param ok true = potvrzeno (OK), false = zrušeno.
     * @pre UI vlákno, dialog "ChooseFileDlgKey" otevřený obalem (user data = fch).
     *      Bez fch dialog jen zavře a vypíše chybu na stderr.
     * @post Dialog zavřený; strukturu fch vlastní dál callback (nebo blokující čekání).
     */
    void imgui_filechooser_finish(bool ok);

#ifdef __cplusplus
}
#endif

#ifdef __cplusplus
#include "libs/igfd/ImGuiFileDialog.h"

/**
 * @brief Připraví konfiguraci IGFD dialogu s pamětí posledního adresáře.
 *
 * Volá se těsně před ImGuiFileDialog::Instance()->OpenDialog(). Podle
 * config.path / config.fileName / config.filePathName (výchozí hodnoty
 * volajícího) a kategorie určí výchozí umístění
 * (baseui_fchooser_lastdir_resolve()): prázdná cesta nebo "." se nahradí
 * zapamatovaným adresářem kategorie.
 *
 * Zároveň si poznamená kategorii otevíraného dialogu; po jeho potvrzení
 * (IsOk) imgui_file_chooser_window() zapamatuje vybraný adresář. Dialog
 * otevřený bez této funkce se nezapamatuje.
 *
 * @param category Kategorie souboru.
 * @param config [in,out] Konfigurace dialogu.
 *
 * @note Thread-safe (volá se i z EMU vlákna přes baseui_filechooser).
 *       Je-li jiný dialog právě otevřený, poznámku o kategorii nemění
 *       (následné OpenDialog stejně nic neotevře).
 */
void imgui_filechooser_prepare_config(baseui_fchooser_category_t category, IGFD::FileDialogConfig &config);
#endif

#endif /* IMGUI_FILECHOOSER_H */
