/**
 * @file media_unsaved_dialog.h
 * @brief Dialog zásahu odmítnutého kvůli neuložitelným změnám média ("... without saving").
 *
 * Zásah GUI, který by zavřel médium nebo mu odpojil zálohu (vysunutí nebo
 * výměna obrazu FDD a Quick Disku, odpojení nebo přepnutí Quick Disku,
 * odpojení a změna RAM disků MZ-1R18 a Pezik), nejdřív ukládá. Když se
 * změny uložit nepodaří, emu vlákno zásah odmítne a zaznamená ho
 * (device_request_refuse_unsaved()). Dialog řekne, co se ztratí (médium,
 * soubor) a proč uložení selhalo, a nabídne:
 *
 * - **Cancel** (výchozí, Enter a Esc): nic se nezmění, médium i změny zůstanou;
 * - **Eject / Replace / Disconnect / Change without saving** (nebezpečná
 *   akce, červeně, UI_BUTTON_DANGER bez Enteru): zásah se zařadí znovu
 *   s výslovným zahozením (device_request_submit_discard()). Co jde uložit,
 *   uloží se; zahodí se jen změny média, které dialog ukázal (a médií
 *   z dřívějších dialogů téhož zásahu), řádek na stderr. Když uložit nejde
 *   ještě jiné médium, zásah se znovu odmítne a dialog se ukáže pro něj.
 *
 * Když uložení odmítla kontrola změněného souboru (`error.file_changed`,
 * soubor mezitím zapsal jiný program), přibude **Overwrite the file**
 * (červeně, bez Enteru): zásah se zařadí znovu se souhlasem soubor přepsat
 * (device_request_submit_overwrite()) a změny média se uloží.
 *
 * Vzor: modál Delete blocks okna kazety (patička DESIGN 5.4, Cancel jako
 * výchozí tlačítko s počátečním fokusem navigace, nevratná akce červeně).
 * Novější odmítnutí nahradí dosud nevyřízené (jen poslední zásah).
 */

#ifndef MEDIA_UNSAVED_DIALOG_H
#define MEDIA_UNSAVED_DIALOG_H

#include <stdbool.h>

#include "device_request.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Předá dialogu zásah odmítnutý kvůli neuložitelným změnám.
 *
 * Volá imgui_device_request_results(), když device_request_take_unsaved()
 * nějaký vrátí. Dialog se otevře, až bude volno (imgui_modal.h).
 *
 * @param u Odmítnutý zásah (zkopíruje se).
 * @pre UI vlákno.
 */
void imgui_media_unsaved_dialog_show(const st_DEVICE_REQ_UNSAVED *u);

/**
 * @brief Nakreslí dialog, pokud čeká odmítnutý zásah (každý snímek).
 * @pre UI vlákno uvnitř snímku ImGui, mimo jiné okno.
 */
void imgui_media_unsaved_dialog(void);

/**
 * @brief Je dialog otevřený nebo čeká na otevření?
 * @return true = čeká odmítnutý zásah.
 * @pre UI vlákno.
 */
bool imgui_media_unsaved_dialog_pending(void);

#ifdef MZTEST_HEADLESS
/**
 * @brief [test] Text tlačítka zahození posledního nakresleného dialogu (přeložený, s "##" ID).
 * @return Popisek, nebo "" bez dialogu.
 */
const char *imgui_media_unsaved_dialog_discard_label(void);

/**
 * @brief [test] Vybere tlačítko dialogu při příštím kreslení.
 * @param discard true = "... without saving", false = Cancel.
 */
void imgui_media_unsaved_dialog_test_pick(bool discard);

/** @brief [test] Vybere "Overwrite the file" při příštím kreslení (bez změněného souboru nic). */
void imgui_media_unsaved_dialog_test_pick_overwrite(void);
#endif

#ifdef __cplusplus
}
#endif

#endif /* MEDIA_UNSAVED_DIALOG_H */
