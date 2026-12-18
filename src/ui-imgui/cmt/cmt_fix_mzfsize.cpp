/**
 * @file cmt_fix_mzfsize.cpp
 * @brief Popup s varováním o souboru MZF delším, než udává jeho hlavička.
 *
 * Jádro kazety (kontrola velikosti MZF) popup aktivuje přes
 * imgui_cmt_fix_mzfsize_popup_activate(); UI vlákno ho kreslí a nabízí
 * ignorovat, zkrátit původní soubor nebo uložit zkrácenou kopii. S volbou
 * automatické opravy (g_cmt.mzfsize_autofix) UI vlákno soubor zkrátí bez
 * dotazu a popup se neukáže.
 */
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "main.h"
#include "libs/sdlapp/sdlapp.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "libs/imgui/imgui.h"
#include "ui-imgui/imgui_modal.h"
#include "ui-imgui/cmt/imgui_cmt.h"
#include <stdio.h>
#include <math.h>
#include <glib.h>
#include <string>

// Lokalizace
#include "i18n.h"

#include "ui-imgui/filechooser/res/CustomFont.h"
#include "emulator/hw-generic/cmt/cmt.h"
#include "emulator/hw-generic/cmt/cmthack.h"
#include "baseui/baseui_tools.h"
#include "baseui/baseui_filechooser.h"
#include "ui-imgui/cmt/cmt_view.h"
#include "ui-imgui/cmt/cmt_tokens.h"

extern "C"
{
    void imgui_cmt_fix_mzfsize_popup_activate(const char *filename, int valid_size, int file_size);
    void imgui_cmt_fix_mzfsize_popup(bool *p_open);
};

typedef struct ui_cmt_mzfsize_t
{
    char *filename;
    int valid_size;
    int file_size;
} ui_cmt_mzfsize_t;

ui_cmt_mzfsize_t g_ui_cmt_mzfsize = {NULL, 0, 0};

/**
 * @brief Stabilní ID popupu MZF Size Warning (část za "###" se nepřekládá).
 *
 * Otevření (imgui_modal_open_when_free()) i BeginPopupModal() s přeloženým
 * titulkem dají totéž ID v každém jazyce.
 */
#define CMT_MZFSIZE_POPUP_ID "###cmt_mzf_size_warning"

/**
 * @brief Šířka textu popupu MZF Size Warning v logických px (vět, cesty a chyby; zalamuje se na ni).
 *
 * Stejná jako šířka zalamování potvrzovacích modálů (UI_CONFIRM_WRAP), aby
 * šířka popupu nezávisela na délce cesty souboru.
 */
#define CMT_MZFSIZE_TEXT_W UI_CONFIRM_WRAP

/**
 * @brief Zámek g_ui_cmt_mzfsize.
 *
 * Popup aktivuje jádro kazety z emu vlákna (otevření pásky, načtení
 * souboru CMT hackem uvnitř instrukce), kreslí ho UI vlákno z kopie.
 */
static GMutex s_mzfsize_lock;

/**
 * @brief U aktuálního souboru je rozhodnuto ptát se popupem (pod s_mzfsize_lock).
 *
 * Nová aktivace příznak nuluje; první kreslení po ní rozhodne: s volbou
 * automatické opravy soubor zkrátí, jinak (nebo když zkrácení selže)
 * příznak nastaví a ukáže se popup. Zaškrtnutí "Fix automatically next
 * time" v otevřeném popupu tak platí až pro další soubor.
 */
static bool s_mzfsize_ask = false;

/**
 * @brief Otevřený potvrzovací dotaz tlačítka Truncate (jen UI vlákno).
 *
 * Nastaví ho Truncate, vynuluje ui_confirm_modal() po odpovědi a nová
 * aktivace popupu. Původní soubor se zkrátí až po potvrzení.
 */
static bool s_truncate_ask = false;

/**
 * @brief Chyba posledního zkrácení souboru, kterou popup ukazuje nad tlačítky (jen UI vlákno).
 *
 * Vlastní ji tento modul (g_strdup, uvolňuje mzfsize_set_error()); NULL =
 * žádná chyba. Platí pro aktuální soubor, nová aktivace ji smaže.
 */
static char *s_truncate_error = NULL;

/**
 * @brief Nastaví nebo smaže chybu zkrácení zobrazenou v popupu.
 * @param text Přeložený text chyby (zkopíruje se); NULL = smazat.
 * @pre UI vlákno.
 */
static void mzfsize_set_error(const char *text)
{
    g_free(s_truncate_error);
    s_truncate_error = text ? g_strdup(text) : NULL;
}

/**
 * @brief Otevře popup s varováním o větším souboru MZF (hook jádra kazety).
 *
 * @param filename Cesta k souboru (zkopíruje se).
 * @param valid_size Velikost podle hlavičky MZF.
 * @param file_size Skutečná velikost souboru.
 * @note Libovolné vlákno (typicky emu vlákno); údaje chrání s_mzfsize_lock.
 */
void imgui_cmt_fix_mzfsize_popup_activate(const char *filename, int valid_size, int file_size)
{
    g_print("MZF file size check: %s (%d) > %d\n", filename, file_size, valid_size);

    g_mutex_lock(&s_mzfsize_lock);
    g_free((gpointer)g_ui_cmt_mzfsize.filename);
    g_ui_cmt_mzfsize.filename = g_strdup(filename);
    g_ui_cmt_mzfsize.valid_size = valid_size;
    g_ui_cmt_mzfsize.file_size = file_size;
    s_mzfsize_ask = false;
    g_mutex_unlock(&s_mzfsize_lock);
    g_gui->showCmtFixMzfsizeWindow = true;
}

/**
 * @brief Ohlásí výsledek uložení zkrácené kopie v okně Virtual CMT a vypíše ho do konzole.
 *
 * Řádek zpráv okna kazety (cmt_view_post()); při skrytém okně jde chyba do
 * modálního okna zpráv a informace se zahodí. Chyba se vypíše i na stderr,
 * informace na stdout.
 *
 * @param level Úroveň (CMT_VIEW_MSG_ERROR nebo CMT_VIEW_MSG_INFO).
 * @param msg Přeložený text zprávy (UTF-8); funkce ho nepřebírá.
 * @pre UI vlákno.
 */
static void mzfsize_report(en_CMT_VIEW_MSG_LEVEL level, const char *msg)
{
    if (level == CMT_VIEW_MSG_ERROR)
        fprintf(stderr, "%s\n", msg);
    else
        g_print("%s\n", msg);
    cmt_view_post(msg, level);
}

/**
 * @brief Callback dialogu "Save MZF file as" - uloží MZF zkrácený na platnou délku.
 *
 * Pokud uživatel dialog potvrdil, zkopíruje z původního souboru prvních
 * valid_size bajtů (velikost podle hlavičky MZF) do zvoleného souboru.
 * Dialog je ukládací (baseui_filechooser_save_file()): na přepsání
 * existujícího souboru se zeptal sám, potvrzený soubor se přepíše.
 * Cílová cesta bez přípony .mzf, .m12 nebo .mzt dostane příponu .mzf;
 * existuje-li takový soubor, zkouší se jména s příponou _1 .. _100.
 * Úspěch i chyby čtení a zápisu se ohlásí v okně Virtual CMT
 * (mzfsize_report(): řádek zpráv, při skrytém okně okno zpráv) a vypíší
 * do konzole; výsledek se volajícímu nevrací.
 *
 * @param fch Dialog výběru souboru; fch->user_data je ui_cmt_mzfsize_t
 *            alokovaný přes g_new0 (filename přes g_strdup).
 *
 * Vlastnictví: funkce přebírá fch i user_data. Na všech cestách volá
 * baseui_filechooser_destroy(fch) a uvolní srcFile->filename i srcFile
 * (g_free); po návratu jsou fch i user_data neplatné. Pracovní buffer
 * (g_new) uvolní g_free.
 *
 * Cestu fch->selected_filePathName (g_strdup v imgui_filechooser.cpp)
 * funkce převezme (v fch ji vynuluje, aby ji baseui_filechooser_destroy()
 * neuvolnila podruhé) a výslednou cestu (převzatou, nebo novou
 * z g_string_free(gs, FALSE) s doplněnou příponou) uvolní sama přes g_free.
 * Dříve se ve větvi bez platné přípony převzatá cesta uvolnila free()
 * a pak znovu v baseui_filechooser_destroy() (dvojí uvolnění) a nová
 * cesta se neuvolnila vůbec. Soubor otevřený při zkoušení, zda jméno
 * existuje, se hned zavře (dříve zůstával otevřený, až 100 FILE*).
 */
void imgui_cmt_fix_mzfsize_saveas_cb(baseui_fchooser_t *fch)
{
    ui_cmt_mzfsize_t *srcFile = (ui_cmt_mzfsize_t *)fch->user_data;

    if (fch->state != BASEUI_FCHOOSER_STATE_CLOSED_OK)
    {
        baseui_filechooser_destroy(fch);
        g_free(srcFile->filename);
        g_free(srcFile);
        return;
    };

    /* převzetí cesty: destroy ji pak neuvolní (vzor imgui_cmt_tape_save_as_cb) */
    char *new_filepath = fch->selected_filePathName;
    fch->selected_filePathName = NULL;
    if (new_filepath)
    {
        // ziskame priponu souboru
        const char *fileext = baseui_filechooser_get_extension_ptr(new_filepath);
        if (fileext != NULL)
        {
            if ((0 != strcasecmp(fileext, ".mzf")) && (0 != strcasecmp(fileext, ".m12")) && (0 != strcasecmp(fileext, ".mzt")))
            {
                fileext = NULL;
            };
        };

        if (fileext == NULL)
        {
            GString *gs = g_string_new(0);
            bool name_free = false;

            /* první neexistující jméno <cesta>.mzf, <cesta>_1.mzf .. <cesta>_100.mzf;
             * otevřený zkušební soubor se hned zavře (dříve zůstal otevřený) */
            for (int i = 0; i <= 100; i++)
            {
                g_string_printf(gs, "%s", new_filepath);
                if (i != 0)
                {
                    g_string_append_printf(gs, "_%d", i);
                };
                g_string_append(gs, ".mzf");
                FILE *tst_fh = baseui_tools_file_open(gs->str, "rb+");
                if (!tst_fh)
                {
                    name_free = true;
                    break;
                };
                baseui_tools_file_close(tst_fh);
            };

            if (!name_free)
            {
                g_string_free(gs, TRUE);
                char *msg = g_strdup_printf(_("The truncated MZF file could not be saved: no free file name for %s.mzf."), new_filepath);
                mzfsize_report(CMT_VIEW_MSG_ERROR, msg);
                g_free(msg);
                g_free(new_filepath);
                new_filepath = NULL;
            }
            else
            {
                g_free(new_filepath);
                new_filepath = g_string_free(gs, FALSE);
            };
        };

        if (new_filepath)
        {
            /* chyba čtení zdroje / zápisu cíle (NULL = uloženo) */
            char *err = NULL;
            FILE *fh_src = baseui_tools_file_open(srcFile->filename, "rb");
            if (fh_src)
            {
                uint8_t *buffer = g_new(uint8_t, srcFile->valid_size);
                if ((unsigned)srcFile->valid_size == baseui_tools_file_read(buffer, 1, srcFile->valid_size, fh_src))
                {
                    FILE *fh_dst = baseui_tools_file_open(new_filepath, "wb");
                    if (fh_dst)
                    {
                        if ((unsigned)srcFile->valid_size != baseui_tools_file_write(buffer, 1, srcFile->valid_size, fh_dst))
                        {
                            err = g_strdup_printf(_("The truncated MZF file could not be saved to %s: %s"), new_filepath,
                                                  baseui_tools_strerror());
                        };
                        /* data z vyrovnávací paměti CRT jdou na disk až při zavření (plný disk) */
                        if (fclose(fh_dst) != 0 && !err)
                        {
                            err = g_strdup_printf(_("The truncated MZF file could not be saved to %s: %s"), new_filepath,
                                                  baseui_tools_strerror());
                        };
                    }
                    else
                    {
                        err = g_strdup_printf(_("The truncated MZF file could not be saved to %s: %s"), new_filepath,
                                              baseui_tools_strerror());
                    };
                }
                else
                {
                    err = g_strdup_printf(_("The truncated MZF file could not be saved: cannot read %s (%s)."), srcFile->filename,
                                          baseui_tools_strerror());
                };

                baseui_tools_file_close(fh_src);
                g_free(buffer);
            }
            else
            {
                err = g_strdup_printf(_("The truncated MZF file could not be saved: cannot read %s (%s)."), srcFile->filename,
                                      baseui_tools_strerror());
            };

            if (err)
            {
                mzfsize_report(CMT_VIEW_MSG_ERROR, err);
                g_free(err);
            }
            else
            {
                char *msg = g_strdup_printf(_("Truncated copy of the MZF file saved as %s."), new_filepath);
                mzfsize_report(CMT_VIEW_MSG_INFO, msg);
                g_free(msg);
            };
        };
    };

    g_free(new_filepath);
    baseui_filechooser_destroy(fch);
    g_free(srcFile->filename);
    g_free(srcFile);
}

/**
 * @brief Vykreslí modální popup "MZF Size Warning" (MZF větší než podle hlavičky).
 *
 * Rozvržení: formulář (soubor, počet bajtů navíc), věty zalomené na
 * CMT_MZFSIZE_TEXT_W, dvě zaškrtávátka a patička dialogu (DESIGN 5.4)
 * zleva Ignore (i Esc), nevratné Truncate červeně a hlavní Save as...
 * (i Enter). Truncate po potvrzení vnořeným dotazem ui_confirm_modal()
 * zkrátí původní soubor na valid_size; úspěch ohlásí řádek zpráv okna
 * Virtual CMT a popup se zavře, při chybě popup zůstane a ukáže ji nad
 * tlačítky. Save as... otevře ukládací dialog s dotazem na přepsání
 * existujícího souboru pro zkrácenou kopii (zpracuje ho
 * imgui_cmt_fix_mzfsize_saveas_cb()). Esc ani Enter ze snímku otevření
 * a při otevřeném dotazu Truncate se nepočítají.
 * Údaje bere z kopie g_ui_cmt_mzfsize pořízené pod s_mzfsize_lock.
 *
 * S volbou automatické opravy (g_cmt.mzfsize_autofix, zaškrtávátko
 * "Fix automatically next time" v popupu a položka menu CMT Options) se
 * popup neukáže: soubor se hned zkrátí na valid_size, výsledek ohlásí
 * řádek zpráv okna Virtual CMT (cmt_view_post(), informace) a výpis na
 * stdout. Když zkrácení selže, ukáže se popup jako bez volby.
 *
 * @param p_open Příznak zobrazení okna; tlačítka ho nastaví na false.
 *
 * Vlastnictví: pro Save As alokuje ui_cmt_mzfsize_t (g_new0, filename
 * g_strdup) a předá ho dialogu jako user_data; uvolní ho callback, a když
 * dialog vůbec nevznikne (NULL), uvolní ho tato funkce.
 * @pre UI vlákno uvnitř ImGui snímku.
 */
void imgui_cmt_fix_mzfsize_popup(bool *p_open)
{
    /* Kopie údajů: activate je smí z emu vlákna kdykoli přepsat. */
    g_mutex_lock(&s_mzfsize_lock);
    ui_cmt_mzfsize_t cur = g_ui_cmt_mzfsize;
    cur.filename = g_strdup(g_ui_cmt_mzfsize.filename ? g_ui_cmt_mzfsize.filename : "");
    bool ask = s_mzfsize_ask;
    s_mzfsize_ask = true;
    g_mutex_unlock(&s_mzfsize_lock);

    /* nový soubor: dotaz a chyba minulého Truncate neplatí */
    if (!ask)
    {
        s_truncate_ask = false;
        mzfsize_set_error(NULL);
    };

    /* automatická oprava (rozhoduje první kreslení po aktivaci): zkrátit bez
     * dotazu; popup jen když zkrácení selže */
    if (!ask && g_cmt.mzfsize_autofix)
    {
        if (0 == baseui_tools_file_truncate(cur.filename, cur.valid_size))
        {
            g_print("MZF file truncated automatically: %s (%d -> %d)\n", cur.filename, cur.file_size, cur.valid_size);
            char *base = g_path_get_basename(cur.filename);
            char *msg = g_strdup_printf(_("MZF file %s was truncated by %d bytes to the size in its header."), base,
                                        cur.file_size - cur.valid_size);
            cmt_view_post(msg, CMT_VIEW_MSG_INFO);
            g_free(msg);
            g_free(base);
            *p_open = false;
            g_free(cur.filename);
            return;
        };
        /* popup ukáže, proč se automatická oprava nepovedla */
        char *err = g_strdup_printf(_("The MZF file could not be truncated: %s"), baseui_tools_strerror());
        fprintf(stderr, "%s\n", err);
        mzfsize_set_error(err);
        g_free(err);
    };

    /* jen při volnu: jinak by OpenPopup() zavřel jiný otevřený modál (imgui_modal.h);
     * ID nezávislé na překladu titulku ("###") */
    imgui_modal_open_when_free(CMT_MZFSIZE_POPUP_ID);

    char title[160];
    snprintf(title, sizeof(title), "%s%s", _("MZF Size Warning"), CMT_MZFSIZE_POPUP_ID);
    /* uprostřed okna Virtual CMT, celý v pracovní ploše monitoru */
    imgui_cmt_window_modal_next_pos(title);
    if (ImGui::BeginPopupModal(title, NULL, ImGuiWindowFlags_AlwaysAutoResize))
    {
        /* Esc ze snímku otevření a Esc, kterým se zavírá vnořený dotaz Truncate, se nepočítá */
        const bool appearing = ImGui::IsWindowAppearing();
        const bool esc = !appearing && !s_truncate_ask && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows | ImGuiFocusedFlags_NoPopupHierarchy)
                         && ImGui::IsKeyPressed(ImGuiKey_Escape, false);

        /* údaje jako formulář o dvou sloupcích (dřív tabulka s dvojtečkou ve vlastním sloupci, N08);
         * šířka textu pevná v logických px, aby zalamování nezáviselo na délce cesty */
        const float text_w = ui_px(CMT_MZFSIZE_TEXT_W);
        const char *labels[2] = {_("MZF file"), _("Exceeded bytes")};
        ImGui::Dummy(ImVec2(text_w, 0.0f));
        if (ui_form_begin("cmt_mzf_size", labels, 2))
        {
            ui_form_row(labels[0]);
            {
                /* cesta neproporcionálním písmem, zalomená na šířku sloupce */
                UiMonoFontScope mono;
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ui_form_control_width());
                ImGui::TextUnformatted(cur.filename);
                ImGui::PopTextWrapPos();
            }
            ui_form_row(labels[1]);
            ImGui::Text("%d", cur.file_size - cur.valid_size);
            ui_form_end();
        };

        ui_divider();

        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + text_w);
        ImGui::TextUnformatted(_("This MZF file is bigger than the size in its header."));
        ui_gap(UI_ROW_GAP);
        ImGui::TextUnformatted(_("This can happen, for example, when the MZF file is exported from CP/M."));
        ImGui::TextUnformatted(_("You can ignore it or truncate the original file."));
        ImGui::TextUnformatted(_("Save as... is recommended: it creates a truncated copy of this file."));
        ImGui::PopTextWrapPos();

        ui_divider();

        bool check_enabled = CMT_TEST_MZFSIZE_CHECK_ENABLED;
        if (ui_checkbox(_L("MZF size check enabled"), &check_enabled))
        {
            cmt_mzfsize_check_set((CMT_TEST_MZF_SIZE_CHECK_ENABLED) ? CMT_MZFSIZE_CHECK_DISABLED : CMT_MZFSIZE_CHECK_ENABLED);
        };

        /* předvolba: příště zkrátit bez dotazu (jen se zapnutou kontrolou) */
        ImGui::BeginDisabled(!check_enabled);
        bool autofix = g_cmt.mzfsize_autofix != 0;
        if (ui_checkbox(_L("Fix automatically next time"), &autofix))
        {
            cmt_mzfsize_autofix_set(autofix ? 1 : 0);
        };
        ImGui::EndDisabled();
        /* bublina se zalamováním i nad zakázaným prvkem (V285) */
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))
            ui_tooltip_show(_("An MZF file longer than its header says is truncated\n"
                              "to the right size without asking."));

        /* patička (DESIGN 5.4): Ignore (Esc), nevratné Truncate červeně (bez Enteru), hlavní Save as... vpravo
         * (Enter); chyba posledního zkrácení (Truncate nebo automatická oprava) nad tlačítky */
        const char *l_ignore = _L("Ignore");
        const char *l_truncate = _L("Truncate");
        const char *l_saveas = _L("Save as...");
        const char *buttons[3] = {l_ignore, l_truncate, l_saveas};
        if (s_truncate_error)
        {
            ui_gap(UI_GROUP_GAP);
            ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_RED_TEXT));
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + text_w);
            ImGui::TextUnformatted(s_truncate_error);
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
            ui_test_mark("mzf.error");
        };
        ui_dialog_footer_begin(NULL, buttons, 3);
        const bool do_ignore = ui_dialog_footer_button(l_ignore, UI_BUTTON_DEFAULT);
        ui_test_mark("mzf.ignore");
        const bool do_truncate = ui_dialog_footer_button_ex(l_truncate, UI_BUTTON_DANGER, false);
        ui_test_mark("mzf.truncate");
        const bool do_saveas = ui_dialog_footer_button(l_saveas, UI_BUTTON_PRIMARY);
        ui_test_mark("mzf.saveas");
        ui_dialog_footer_end();

        if (do_ignore || esc)
        {
            // Akce ignorování
            *p_open = false;
            ImGui::CloseCurrentPopup();
        }

        if (do_truncate)
        {
            /* zkrácení původního souboru je nevratné: nejdřív dotaz (V279) */
            s_truncate_ask = true;
        }

        if (do_saveas && !do_ignore && !esc)
        {
            // Akce uložení jako
            *p_open = false;
            ImGui::CloseCurrentPopup();

            ui_cmt_mzfsize_t *srcFile = g_new0(ui_cmt_mzfsize_t, 1);
            srcFile->filename = g_strdup(cur.filename);
            srcFile->valid_size = cur.valid_size;
            srcFile->file_size = cur.file_size;

            /* ukládací dialog: na existující soubor se zeptá (ConfirmOverwrite, V279; dřív dialog
             * typu RW soubor přepsal bez dotazu) */
            const char *title = _("Save MZF file as");
            baseui_fchooser_t *fch = baseui_filechooser_save_file(BASEUI_FCHOOSER_CAT_MZF, title, ".mzf, .m12, .mzt", NULL, NULL, "newfile.mzf", imgui_cmt_fix_mzfsize_saveas_cb, srcFile);
            if (!fch)
            {
                /* dialog nevznikl a callback se nezavolá: srcFile uvolnit tady */
                fprintf(stderr, "%s(%d): filechooser error\n", __FILE__, __LINE__);
                g_free(srcFile->filename);
                g_free(srcFile);
            };
        }

        /* dotaz Truncate vnořený v popupu; Enter / Esc, které ho vyřídily, popup pod ním nedostane */
        char *base = g_path_get_basename(cur.filename);
        char *question = g_strdup_printf(_("Truncate %s by %d bytes to the size in its header? The original file is changed "
                                           "and the cut bytes cannot be restored."),
                                         base, cur.file_size - cur.valid_size);
        const int answer = ui_confirm_modal("cmt_mzf_truncate", &s_truncate_ask, _("Truncate MZF File"), question, _L("Truncate"), true);
        g_free(question);
        if (answer == 1)
        {
            if (0 == baseui_tools_file_truncate(cur.filename, cur.valid_size))
            {
                g_print("MZF file truncated: %s (%d -> %d)\n", cur.filename, cur.file_size, cur.valid_size);
                char *msg = g_strdup_printf(_("MZF file %s was truncated by %d bytes to the size in its header."), base,
                                            cur.file_size - cur.valid_size);
                cmt_view_post(msg, CMT_VIEW_MSG_INFO);
                g_free(msg);
                mzfsize_set_error(NULL);
                *p_open = false;
                ImGui::CloseCurrentPopup();
            }
            else
            {
                /* popup zůstane: chyba nad tlačítky, uživatel může zvolit Save As nebo Ignore */
                char *err = g_strdup_printf(_("The MZF file could not be truncated: %s"), baseui_tools_strerror());
                fprintf(stderr, "%s\n", err);
                mzfsize_set_error(err);
                g_free(err);
            };
        };
        g_free(base);

        ImGui::EndPopup();
    };
    g_free(cur.filename);
}
