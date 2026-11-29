/**
 * @file dsk_create_window.h
 * @brief Informační okno - DSK tools přemístěny do samostatné aplikace mzdisk
 *
 * Původní DSK Create dialog (=interní GUI pro vytváření DSK image souborů)
 * byl odstraněn. Funkcionalita je nyní v samostatné aplikaci `mzdisk`:
 *   https://github.com/michalhucik/mzdisk
 *
 * Toto okno už jen zobrazí informaci s URL a patičku dialogu Copy URL /
 * Open URL / Close (Close je hlavní tlačítko, Enter).
 */

#ifndef DSK_CREATE_WINDOW_H
#define DSK_CREATE_WINDOW_H

#ifdef __cplusplus
extern "C"
{
#endif
    /**
     * @brief Vykreslí okno DSK Tools - mzdisk (oznámení o aplikaci mzdisk s URL).
     *
     * Volá se každý snímek. Copy URL zkopíruje URL do schránky a okno
     * nechá otevřené; Open URL otevře URL v prohlížeči systému
     * (Platform_OpenInShellFn) a po úspěchu okno zavře, při neúspěchu nebo
     * bez obsluhy systému okno nechá a ukáže zprávu; Close, Enter, Esc
     * a křížek okno zavřou. Okno má rám uikit (ui_window_begin(), ID
     * "dsk_info_window"): globální zkratky emulátoru platí při jeho fokusu.
     *
     * @param p_open Viditelnost okna (tlačítka ji nastaví na false); NULL nebo false = nic se nekreslí.
     * @pre UI vlákno uvnitř snímku ImGui.
     */
    void imgui_dsk_create_window(bool *p_open);
#ifdef __cplusplus
}
#endif

#endif /* DSK_CREATE_WINDOW_H */
