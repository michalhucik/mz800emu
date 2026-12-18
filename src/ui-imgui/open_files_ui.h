/**
 * @file open_files_ui.h
 * @brief Otevření souborů z příkazové řádky, z dalšího spuštění emulátoru a puštěných na hlavní okno.
 *
 * Kroky fronty (app/open_files.h) se vyřizují po jednom: další čeká, dokud je
 * otevřený nějaký dialog nebo menu, běží dotaz na neuložené změny nebo emu
 * vlákno neprovedlo předchozí zásah. Všechno jde stejnými zásahy jako volby
 * v menu, takže platí i jejich dotazy a odmítnutí při záznamu vstupů.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 */

#ifndef OPEN_FILES_UI_H
#define OPEN_FILES_UI_H

/**
 * @brief Vyzvedne soubory puštěné na hlavní okno a vyřídí nejvýš jeden krok fronty.
 * @pre UI vlákno uvnitř snímku ImGui, po okně Virtual CMT a dialozích médií; volající nedrží device_state_lock().
 */
void imgui_open_files(void);

#endif /* OPEN_FILES_UI_H */
