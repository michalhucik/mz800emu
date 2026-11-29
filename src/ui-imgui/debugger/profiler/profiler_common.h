/**
 * @file   profiler_common.h
 * @brief  Společné části tří záložek okna CPU Profiler (Functions, Per PC, Coverage).
 *
 * Hlavní tlačítko Start / Stop v liště, šířka sloupce z textu záhlaví
 * a vzorku obsahu, otevření souborového dialogu exportu s výchozím jménem
 * podle času a hledání nejbližšího symbolu na adrese nebo pod ní (Per PC
 * a Coverage). Dřív měla každá záložka vlastní kopii (inventura dávky 10,
 * oddíl 0.5).
 *
 * @par Vlákna
 * Jen UI vlákno, uvnitř snímku ImGui.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef PROFILER_COMMON_H
#define PROFILER_COMMON_H

#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <stddef.h>
#include <stdint.h>

#include <vector>

extern "C" {
#include "emulator/debugger/symbols/sym_db.h"
}

/** @brief Šířka pole filtru záložky Functions v logických px. */
#define PROFILER_FILTER_W 240.0f

/**
 * @brief Hlavní tlačítko lišty Start / Stop podle stavu sběru (modré, s ikonou).
 *
 * Šířka tlačítka je podle delšího z popisků Start a Stop, takže se při
 * přepnutí stavu lišta neposune. Zařadí se do nástrojové lišty za
 * předchozí prvek. ID tlačítka je stejné ve všech záložkách; záložky se
 * kreslí každá pod vlastním ImGui::PushID().
 *
 * @param active  true = sběr běží (tlačítko Stop), false = stojí (Start).
 * @param tooltip Přeložený text bubliny; NULL = žádná.
 * @return true = tlačítko bylo stisknuto.
 * @pre Mezi ui_toolbar_begin() a ui_toolbar_end(), uvnitř ImGui::PushID() záložky.
 * @post Poslední položkou ImGui je tlačítko.
 */
bool profiler_run_button(bool active, const char *tooltip);

/**
 * @brief Šířka sloupce z nejširšího vzorku obsahu a ze záhlaví (verzálky, malé písmo).
 * @param header Jméno sloupce (část od "##" se nepočítá).
 * @param sample Nejširší očekávaný obsah buňky.
 * @param mono   true = obsah se kreslí neproporcionálním písmem.
 * @return Šířka obsahu sloupce v pixelech (bez okrajů buňky).
 * @pre Uvnitř snímku ImGui.
 */
float profiler_col_w(const char *header, const char *sample, bool mono);

/**
 * @brief Otevře souborový dialog exportu (ImGuiFileDialog) s výchozím jménem "<prefix>_RRRRMMDD_hhmmss.<ext>".
 *
 * Dialog je modální, nabízí potvrzení přepsání a začíná ve složce
 * kategorie BASEUI_FCHOOSER_CAT_DBG_EXPORT. Kreslí ho volající přes
 * ui_file_dialog_display(key) každý snímek, dokud ho uživatel nezavře.
 *
 * @param key    Klíč dialogu.
 * @param title  Přeložený titulek dialogu.
 * @param filter Filtr přípon pro ImGuiFileDialog (např. ".csv,.*").
 * @param prefix Začátek výchozího jména souboru.
 * @param ext    Přípona výchozího jména bez tečky.
 * @pre UI vlákno.
 */
void profiler_open_export_dialog(const char *key, const char *title, const char *filter, const char *prefix, const char *ext);

/**
 * @brief Seřazené adresy globálních symbolů (banka 0) pro hledání nejbližšího symbolu na adrese nebo pod ní.
 *
 * Obnovuje se jen po změně databáze symbolů (sym_db_get_version()).
 *
 * Invariant: `addrs` je seřazené vzestupně bez opakování a odpovídá verzi
 * sym_db `version`.
 */
struct ProfilerSymCache {
    std::vector<uint16_t> addrs; /**< Adresy symbolů. */
    unsigned version = ~0u;      /**< Verze sym_db, ke které patří `addrs`. */

    /** @brief Obnoví seznam adres, pokud se databáze symbolů od posledního volání změnila. */
    void update(void);

    /**
     * @brief Nejbližší symbol na adrese @p pc nebo pod ní.
     * @param pc       Adresa.
     * @param[out] off pc minus adresa symbolu (jen při nalezení).
     * @return Symbol (ukazatel do sym_db, platí do její další změny), nebo NULL.
     */
    const st_SYMBOL *nearest(uint16_t pc, unsigned *off) const;
};

/**
 * @brief Text buňky Symbol: "jméno" nebo "jméno+posun" nejbližšího symbolu.
 * @param cache Seznam adres symbolů.
 * @param pc    Adresa.
 * @param buf   Výstup ("" = bez symbolu).
 * @param size  Velikost výstupu.
 */
void profiler_symbol_text(const ProfilerSymCache &cache, uint16_t pc, char *buf, size_t size);

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */

#endif /* PROFILER_COMMON_H */
