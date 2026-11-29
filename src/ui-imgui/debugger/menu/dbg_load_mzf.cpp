/**
 * @file dbg_load_mzf.cpp
 * @brief Okno Debugger: File > Load MZF into RAM... - implementace.
 *
 * Dialog IGFD (klíč "DbgLoadMzfFch", kategorie posledního adresáře MZF)
 * se kreslí přes ui_file_dialog_display() uvnitř okna Debugger. Načtení
 * provede jádro příkazem DBGAPI_CMD_MEDIA_LOAD_MZF (dbgapi.c, týž příkaz
 * jako MCP media_load_mzf): hlavička a tělo souboru do RAM na fstrt,
 * mapování paměti a registry CPU se obnoví, PC se nemění, program se
 * nespustí. Do jádra (src/emulator/) tento modul nesahá, jen příkaz odešle.
 *
 * ----------------------------- License -------------------------------------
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
 *
 * ---------------------------------------------------------------------------
 */

#include "ui-imgui/uikit/ui_scale.h"
#include "main.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <stdio.h>
#include <string.h>
#include <string>
#include <glib.h>
#include <glib/gstdio.h>

#include "libs/imgui/imgui.h"
#include "libs/igfd/ImGuiFileDialog.h"
#include "i18n.h"
#include "debugger/dbgapi_ui.h"
#include "debugger/dbgapi_cmdrq.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#include "ui-imgui/uikit/ui_window.h"
#include "ui-imgui/uikit/ui_table_tool.h"

#include "dbg_load_mzf.h"

/**
 * @brief Limit vyzvednutí příkazu načtení emu vláknem (ms).
 *
 * Za běhu emulace emu vlákno vyzvedá frontu na hranici snímku (20 ms),
 * v pauze hned; po vyzvednutí se čeká na dokončení bez limitu. Stejná
 * hodnota jako ostatní příkazy debuggeru s prací v emu vlákně
 * (DBG_UI_IO_CMD_TIMEOUT_MS), [neověřeno] měřením.
 */
#define DBG_LOAD_MZF_TIMEOUT_MS 1000

/** @brief Klíč dialogu IGFD pro výběr MZF. */
static const char *const DBG_LOAD_MZF_DIALOG_KEY = "DbgLoadMzfFch";

/** @brief Modál chyby je otevřený (ui_message_modal() ho zavře OK, Enter i Esc); úspěch modál neotevírá. */
static bool s_result_open = false;
/** @brief Přeložený celý text výsledku posledního načtení (ukončený nulou): text modálu chyby a bublina stavového řádku. */
static char s_result_text[ 768 ] = "";
/** @brief Krátký přeložený výsledek posledního načtení pro stavový řádek okna Debugger ("" = žádné načtení). */
static char s_status_text[ 384 ] = "";
/** @brief Poslední načtení se povedlo (platí jen při neprázdném s_status_text). */
static bool s_status_ok = false;


extern "C" void dbg_load_mzf_open_dialog(void)
{
    IGFD::FileDialogConfig config;
    config.path = ".";
    config.countSelectionMax = 1;
    config.flags = ImGuiFileDialogFlags_Modal | ImGuiFileDialogFlags_DontShowHiddenFiles | ImGuiFileDialogFlags_ShowDevicesButton;
    imgui_filechooser_prepare_config(BASEUI_FCHOOSER_CAT_MZF, config);
    ImGuiFileDialog::Instance()->OpenDialog(DBG_LOAD_MZF_DIALOG_KEY, _("Load MZF into RAM"), ".mzf,.m12,.*", config);
}


/**
 * @brief Výsledek předběžné kontroly souboru MZF v UI (dbg_load_mzf_precheck()).
 */
typedef enum en_DBG_LOAD_MZF_PRECHECK
{
    DBG_LOAD_MZF_PRECHECK_OK = 0,      /**< soubor jde otevřít, hlavička i tělo podle fsize jsou celé */
    DBG_LOAD_MZF_PRECHECK_NO_HEADER,   /**< soubor nejde otevřít nebo je kratší než hlavička (128 B) */
    DBG_LOAD_MZF_PRECHECK_SHORT_BODY,  /**< soubor je kratší než hlavička + fsize */
} en_DBG_LOAD_MZF_PRECHECK;

/**
 * @brief Zkontroluje soubor MZF dřív, než ho načte jádro.
 *
 * Jádro (CMT hack, cmthack_load_mzf_filename() a načtení těla) při chybě
 * souboru samo volá baseui_error(), které v GUI zařadí okno zpráv s interním
 * jménem funkce. Okno Debugger hlásí chybu vlastním modálem, takže by se
 * o téže chybě ukázaly dvě hlášky. Kontrola proto zachytí stejné chyby
 * souboru, které jádro hlásí (nejde otevřít, hlavička kratší než 128 B,
 * tělo kratší než fsize z hlavičky), a příkaz se pak jádru vůbec nepošle.
 * Do jádra se nesahá.
 *
 * @param path Cesta k souboru (UTF-8), ne NULL.
 * @return Výsledek kontroly; při DBG_LOAD_MZF_PRECHECK_OK se soubor předá jádru.
 * @note Změní-li se soubor mezi kontrolou a načtením (souběh), chybu ohlásí
 *       i jádro jako dřív. Soubor delší, než udává hlavička, kontrola
 *       nepovažuje za chybu (jádro nabídne opravu velikosti, je-li zapnutá).
 * @pre UI vlákno.
 */
static en_DBG_LOAD_MZF_PRECHECK dbg_load_mzf_precheck(const char *path)
{
    FILE *fh = g_fopen(path, "rb");
    if (!fh) return DBG_LOAD_MZF_PRECHECK_NO_HEADER;
    unsigned char hdr[128];
    const size_t got = fread(hdr, 1, sizeof(hdr), fh);
    long file_size = -1;
    if (got == sizeof(hdr) && fseek(fh, 0, SEEK_END) == 0) file_size = ftell(fh);
    fclose(fh);
    if (got != sizeof(hdr) || file_size < 0) return DBG_LOAD_MZF_PRECHECK_NO_HEADER;
    /* fsize: little-endian na offsetu 12h hlavičky (st_MZF_HEADER) */
    const long fsize = (long)hdr[0x12] | ((long)hdr[0x13] << 8);
    if (file_size < (long)sizeof(hdr) + fsize) return DBG_LOAD_MZF_PRECHECK_SHORT_BODY;
    return DBG_LOAD_MZF_PRECHECK_OK;
}


extern "C" bool dbg_load_mzf_file(const char *path)
{
    /* modál jen pro chybu; úspěch hlásí stavový řádek okna (rozhodnutí Michala 2026-11-24) */
    s_result_open = true;
    s_status_ok = false;
    if (!path || !path[0])
    {
        snprintf(s_result_text, sizeof(s_result_text), "%s", _("No MZF file was selected."));
        snprintf(s_status_text, sizeof(s_status_text), "%s", _("Not loaded: no MZF file was selected"));
        return false;
    };

    gchar *base = g_path_get_basename(path);
    /* stavový řádek: při chybě jen jméno souboru, podrobnosti jsou v hlášce */
    snprintf(s_status_text, sizeof(s_status_text), _("Not loaded: %s"), base);

    /* chyby souboru hlásí jen okno (jádro by přidalo vlastní okno zpráv) */
    const en_DBG_LOAD_MZF_PRECHECK pre = dbg_load_mzf_precheck(path);
    if (pre != DBG_LOAD_MZF_PRECHECK_OK)
    {
        if (pre == DBG_LOAD_MZF_PRECHECK_SHORT_BODY)
            snprintf(s_result_text, sizeof(s_result_text), _("The body of the MZF file could not be loaded: %s"), base);
        else
            snprintf(s_result_text, sizeof(s_result_text), _("Cannot open the MZF file or its header is not valid: %s"), base);
        g_free(base);
        return false;
    };

    st_DBGAPI_MEDIA_PARAM p;
    memset(&p, 0, sizeof(p));
    p.slot = DBGAPI_MEDIA_SLOT_NONE;
    p.filepath = path;
    /* Hodnota, kterou jádro nikdy nevrátí: zůstane-li, příkaz se neprovedl (odmítnutí). */
    p.out_result = 1;

    const en_DBGAPI_SUBMIT_STATUS st = dbgapi_ui_submit_cmd_sync_ex(&g_dbgapi_cmdrq_queue,
                                                                    DBGAPI_CMD_MEDIA_LOAD_MZF,
                                                                    DBGAPI_CMD_ORIGIN_USER,
                                                                    &p, NULL,
                                                                    DBG_LOAD_MZF_TIMEOUT_MS);
    bool ok = false;
    if (st == DBGAPI_SUBMIT_OK)
    {
        ok = true;
        const unsigned last = (unsigned)((p.out_load_addr + (p.out_size ? p.out_size - 1u : 0u)) & 0xFFFFu);
        snprintf(s_result_text, sizeof(s_result_text),
                 _("%s was loaded into RAM: 0x%04X to 0x%04X (%u bytes), start address 0x%04X. The program was not started."),
                 base, (unsigned)p.out_load_addr, last, (unsigned)p.out_size, (unsigned)p.out_exec_addr);
        snprintf(s_status_text, sizeof(s_status_text), _("Loaded %s: 0x%04X-0x%04X, %u B, exec 0x%04X"),
                 base, (unsigned)p.out_load_addr, last, (unsigned)p.out_size, (unsigned)p.out_exec_addr);
        s_status_ok = true;
        s_result_open = false;
    }
    else if (st == DBGAPI_SUBMIT_FAILED && p.out_result == -2)
    {
        snprintf(s_result_text, sizeof(s_result_text),
                 _("Cannot open the MZF file or its header is not valid: %s"), base);
    }
    else if (st == DBGAPI_SUBMIT_FAILED && p.out_result == -3)
    {
        snprintf(s_result_text, sizeof(s_result_text),
                 _("The body of the MZF file could not be loaded: %s"), base);
    }
    else if (st == DBGAPI_SUBMIT_FAILED)
    {
        /* -1 (neplatný parametr) i odmítnutí příkazu (záznam vstupů, out_result beze změny) */
        snprintf(s_result_text, sizeof(s_result_text),
                 _("The emulator refused to load %s (for example while inputs are being recorded)."), base);
    }
    else
    {
        /* nevyzvednuto: vypršel limit, plná fronta, ukončování */
        snprintf(s_result_text, sizeof(s_result_text),
                 _("The emulator did not take the request; %s was not loaded."), base);
    };
    g_free(base);
    return ok;
}


extern "C" void dbg_load_mzf_render(void)
{
    if (ui_file_dialog_display(DBG_LOAD_MZF_DIALOG_KEY))
    {
        if (ImGuiFileDialog::Instance()->IsOk())
        {
            const std::string file_path = ImGuiFileDialog::Instance()->GetFilePathName();
            (void)dbg_load_mzf_file(file_path.c_str());
        };
        ImGuiFileDialog::Instance()->Close();
    };
    (void)ui_message_modal("DbgLoadMzfResult", &s_result_open, _("Load MZF into RAM"), s_result_text);
}


extern "C" const char *dbg_load_mzf_status_text(bool *ok)
{
    if (ok) *ok = s_status_ok;
    return s_status_text[0] ? s_status_text : NULL;
}


extern "C" const char *dbg_load_mzf_detail_text(void)
{
    return (s_status_text[0] && s_result_text[0]) ? s_result_text : NULL;
}


#ifdef MZTEST_HEADLESS
extern "C" const char *dbg_load_mzf_test_result_text(void)
{
    return s_result_text;
}

extern "C" bool dbg_load_mzf_test_result_open(void)
{
    return s_result_open;
}
#endif

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
