/**
 * @file membrowser_fileio.h
 * @brief Load BIN / Save BIN Memory Browseru: modály rozsahu a souborové dialogy.
 *
 * Wrap nad ImGuiFileDialog (IGFD). Umožňuje uživateli dumpnout obsah
 * vybraného regionu do .bin souboru, nebo opačně nahrát .bin do
 * regionu (jen pro zapisovatelné regiony). I/O chodí přes dbgapi_regions
 * adapter (membrowser_io), tj. respektuje banking a R/O ochranu. Formát
 * souboru je holý obsah bajtů bez hlavičky.
 *
 * Postup:
 *   - Save: modál rozsahu (Whole region, From, Size), pak souborový dialog,
 *     pak zápis souboru.
 *   - Load: souborový dialog, pak modál rozsahu (Whole file, To, Size,
 *     Source offset), pak zápis do regionu.
 *
 * Dialogy patří instanci Memory Browseru, která je otevřela: kreslí je
 * jen její okno a výsledek (úspěch i chyba) se ukáže v jejím stavovém
 * řádku (membrowser_status, dřív samostatná okna Save error a Load result,
 * V176). Stav je jeden (modál blokuje druhou operaci).
 *
 * Práci se souborem dělají membrowser_fileio_save_bytes(),
 * membrowser_fileio_load_bytes() a membrowser_fileio_file_size(); volají je
 * dialogy i testy (bez souborového dialogu), cesty jsou v UTF-8.
 *
 * ----------------------------- License -------------------------------------
 *
 * GPL-3.0-or-later.
 *
 * ---------------------------------------------------------------------------
 */

#ifndef MEMBROWSER_FILEIO_H
#define MEMBROWSER_FILEIO_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Začne Save BIN: modál rozsahu regionu, pak souborový dialog.
 *
 * Pro region bez velikosti (odpojený) nic nedělá.
 *
 * @param instance_idx Instance, které dialogy patří.
 * @param region_id    ID regionu z výčtu instance.
 * @pre UI vlákno.
 * @post Příští membrowser_fileio_render_dialogs() téže instance otevře modál rozsahu.
 */
void membrowser_fileio_open_save ( int instance_idx, int region_id );

/**
 * @brief Začne Load BIN: souborový dialog, pak modál rozsahu.
 *
 * Do regionu jen pro čtení se načíst nedá: funkce dialog neotevře a ve
 * stavovém řádku instance řekne proč (dřív chyba až po výběru souboru
 * a rozsahu).
 *
 * @param instance_idx Instance, které dialogy patří.
 * @param region_id    ID regionu z výčtu instance.
 * @pre UI vlákno.
 */
void membrowser_fileio_open_load ( int instance_idx, int region_id );

/**
 * @brief Kreslí modály rozsahu a souborové dialogy instance (každý snímek z okna instance).
 *
 * Kreslí jen instance, které dialogy patří; ostatní instance volání
 * nic neudělá (dřív kreslila první instance snímku). Souborové dialogy
 * kreslí ui_file_dialog_display() (výchozí a nejmenší velikost).
 *
 * @param instance_idx Instance, jejíž okno kreslí.
 * @pre Uvnitř okna instance, mezi NewFrame a EndFrame.
 */
void membrowser_fileio_render_dialogs ( int instance_idx );

/**
 * @brief Instance zaniká (okno #2 až #5 zavřené): zavře její dialogy a zahodí rozpracovanou operaci.
 * @param instance_idx Index instance.
 */
void membrowser_fileio_instance_closed ( int instance_idx );

/**
 * @brief Uloží bajty regionu do souboru (Save BIN po potvrzení souborového dialogu).
 *
 * Volá ji souborový dialog Save s rozsahem schváleným v modálu rozsahu
 * a testy bez dialogu. Rozsah se ořízne na konec regionu. Soubor se
 * otevře g_fopen(path, "wb") (cesta v UTF-8 nezávisle na locale CRT;
 * existující soubor se přepíše) a bajty se čtou přes adaptér regionu
 * (membrowser_io_make_emu_backend(), jen čtení).
 *
 * Výsledek jde do stavového řádku instance @p instance_idx
 * (MB_STATUS_SRC_FILE): úspěch "Saved N bytes to <jméno>", chyba "From
 * offset out of range", "Nothing to save (size is zero)", "Cannot open
 * file for writing" nebo "Save failed (I/O error)" (soubor pak může zůstat
 * zkrácený).
 *
 * @param instance_idx Instance, jejíž stavový řádek dostane výsledek.
 * @param region_id    ID regionu.
 * @param path         Cílový soubor (UTF-8).
 * @param from         Posun prvního bajtu v regionu.
 * @param size         Počet bajtů.
 * @return true = soubor zapsán celý.
 * @pre UI vlákno, kontext ImGui existuje (stavový řádek bere čas z ImGui).
 */
bool membrowser_fileio_save_bytes ( int instance_idx, int region_id, const char *path, uint64_t from, uint64_t size );

/**
 * @brief Nahraje bajty souboru do regionu (Load BIN po potvrzení modálu rozsahu).
 *
 * Volá ji modál rozsahu Load a testy bez dialogu. Rozsah se ořízne na
 * konec regionu. Soubor se otevře g_fopen(path, "rb") (cesta v UTF-8
 * nezávisle na locale CRT), od posunu @p src_off se čte po blocích 1 MiB
 * a zapisuje přes adaptér regionu (fronta dbgapi; za běhu emulace čeká
 * každý blok na konec snímku).
 *
 * Výsledek jde do stavového řádku instance @p instance_idx: úspěch
 * "Loaded N bytes from <jméno>", chyba "Region is read-only", "To offset
 * out of range", "Nothing to load (size is zero)", "Cannot open file for
 * reading", "Cannot seek source file", "Source file ended before requested
 * size" nebo "Load failed (write error)" (část bajtů už může být zapsaná).
 *
 * @param instance_idx Instance, jejíž stavový řádek dostane výsledek.
 * @param region_id    ID regionu (zapisovatelného).
 * @param path         Zdrojový soubor (UTF-8).
 * @param to           Posun prvního zapisovaného bajtu v regionu.
 * @param size         Počet bajtů.
 * @param src_off      Posun ve zdrojovém souboru.
 * @return true = všechny bajty zapsané.
 * @pre UI vlákno, kontext ImGui existuje; fronta dbgapi má obsluhu (emu vlákno).
 */
bool membrowser_fileio_load_bytes ( int instance_idx, int region_id, const char *path, uint64_t to, uint64_t size, uint64_t src_off );

/**
 * @brief Velikost souboru pro Load BIN (po výběru souboru v dialogu).
 *
 * g_stat() s cestou v UTF-8 nezávisle na locale CRT.
 *
 * @param path Cesta (UTF-8).
 * @return Velikost v bajtech; 0 pro prázdný soubor i pro chybu (soubor neexistuje, nejde zjistit).
 */
uint64_t membrowser_fileio_file_size ( const char *path );

/**
 * @brief [test] Nastaví chybu uložení nebo načtení ve stavovém řádku instance (jako po selhání souboru).
 *
 * Pro testy bez okna systému, které nemohou projít souborovým dialogem.
 *
 * @param instance_idx Instance.
 * @param save         true = chyba uložení, false = chyba načtení (stejná hláška, jen pro čitelnost testu).
 * @param msg          Text; NULL nebo "" hlášku smaže.
 */
void membrowser_fileio_test_set_error ( int instance_idx, bool save, const char *msg );

#ifdef __cplusplus
}
#endif

#endif /* MEMBROWSER_FILEIO_H */
